#include "http_server.h"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace obs_music_dock {

namespace {

std::wstring Utf8ToWidePath(const std::string& utf8) {
    if (utf8.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

std::string ReadTextFileUtf8(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void AddCorsHeaders(httplib::Response& res) {
    res.set_header("Access-Control-Allow-Origin", "*");
    res.set_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    res.set_header("Access-Control-Allow-Headers", "Content-Type");
}

std::string EscapeHtml(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

} // namespace

void EventHub::Publish(const std::string& eventName, const std::string& jsonPayload) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shuttingDown_) return;
    seq_++;
    lastEvent_ = "id: " + std::to_string(seq_) + "\nevent: " + eventName + "\ndata: " + jsonPayload + "\n\n";
    cv_.notify_all();
}

void EventHub::Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    shuttingDown_ = true;
    cv_.notify_all();
}

bool EventHub::WaitNext(uint64_t& lastSeq, std::string& outFormattedSse, int timeoutMs) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (shuttingDown_) return false;

    cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this, lastSeq]() {
        return shuttingDown_ || seq_ > lastSeq;
    });

    if (shuttingDown_) return false;

    if (seq_ > lastSeq) {
        lastSeq = seq_;
        outFormattedSse = lastEvent_;
    } else {
        // Heartbeat keeps SSE connection healthy and detects disconnected clients
        outFormattedSse = ": ping\n\n";
    }
    return true;
}

HttpServer::HttpServer(SettingsStore& settingsStore, MediaController& mediaController, TwirSync& twirSync)
    : settingsStore_(settingsStore), mediaController_(mediaController), twirSync_(twirSync) {}

HttpServer::~HttpServer() {
    Stop();
}

void HttpServer::SetupRoutes(const std::string& dataDirUtf8) {
    std::filesystem::path dataDir(Utf8ToWidePath(dataDirUtf8));
    auto serveHtml = [dataDir](const std::string& filename, httplib::Response& res) {
        std::string content = ReadTextFileUtf8(dataDir / Utf8ToWidePath(filename));
        if (content.empty()) {
            res.status = 404;
            res.set_content("File not found: " + filename, "text/plain; charset=utf-8");
            return;
        }
        res.set_header("Cache-Control", "no-store");
        res.set_content(std::move(content), "text/html; charset=utf-8");
    };

    server_.Options(R"(.*)", [](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        res.status = 204;
    });

    server_.Get("/", [serveHtml](const httplib::Request&, httplib::Response& res) { serveHtml("index.html", res); });
    server_.Get("/index.html", [serveHtml](const httplib::Request&, httplib::Response& res) {
        serveHtml("index.html", res);
    });
    server_.Get("/overlay", [serveHtml](const httplib::Request&, httplib::Response& res) {
        serveHtml("overlay.html", res);
    });
    server_.Get("/overlay.html", [serveHtml](const httplib::Request&, httplib::Response& res) {
        serveHtml("overlay.html", res);
    });

    // Lightweight JSON state (no heavy base64 album art blob)
    server_.Get("/api/state", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        res.set_header("Cache-Control", "no-store");
        res.set_content(mediaController_.GetState().ToJson().dump(), "application/json; charset=utf-8");
    });

    // Alias for convenience
    server_.Get("/api/media", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        res.set_header("Cache-Control", "no-store");
        res.set_content(mediaController_.GetState().ToJson().dump(), "application/json; charset=utf-8");
    });

    // Cached raw album art bytes with ETag
    server_.Get("/api/art", [this](const httplib::Request& req, httplib::Response& res) {
        AddCorsHeaders(res);
        ArtData art = mediaController_.GetArt();
        if (art.bytes.empty()) {
            res.status = 204;
            return;
        }
        std::string etag = "\"art-" + std::to_string(art.version) + "\"";
        if (req.has_header("If-None-Match") && req.get_header_value("If-None-Match") == etag) {
            res.status = 304;
            return;
        }
        res.set_header("ETag", etag);
        res.set_header("Cache-Control", "no-store, no-cache, must-revalidate");
        res.set_content(reinterpret_cast<const char*>(art.bytes.data()), art.bytes.size(), art.mime);
    });

    server_.Get("/api/settings", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        res.set_header("Cache-Control", "no-store");
        res.set_content(settingsStore_.Get().ToJson().dump(), "application/json; charset=utf-8");
    });

    server_.Post("/api/settings", [this](const httplib::Request& req, httplib::Response& res) {
        AddCorsHeaders(res);
        try {
            json patch = json::parse(req.body);
            Settings updated = settingsStore_.Update(patch, true);
            mediaController_.RequestRefresh();
            res.set_content(updated.ToJson().dump(), "application/json; charset=utf-8");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error":"invalid_json"})", "application/json; charset=utf-8");
        }
    });

    auto handleControl = [this](const httplib::Request& req, httplib::Response& res) {
        AddCorsHeaders(res);
        std::string cmd = req.matches[1];
        if (cmd != "playpause" && cmd != "next" && cmd != "prev") {
            res.status = 400;
            res.set_content(R"({"error":"unknown_command"})", "application/json; charset=utf-8");
            return;
        }
        mediaController_.SendCommand(cmd);
        res.set_content(R"({"status":"ok"})", "application/json; charset=utf-8");
    };
    server_.Post(R"(/api/control/(.*))", handleControl);
    server_.Get(R"(/api/control/(.*))", handleControl);

    server_.Post("/api/test", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        BroadcastTest();
        res.set_content(R"({"status":"ok"})", "application/json; charset=utf-8");
    });

    // Twir OAuth callback & status API
    server_.Get("/api/twir/status", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        res.set_header("Cache-Control", "no-store");
        res.set_content(twirSync_.GetStatus().ToJson().dump(), "application/json; charset=utf-8");
    });

    server_.Post("/api/twir/sync", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        twirSync_.ForceResync(mediaController_.GetState());
        res.set_content(R"({"status":"ok"})", "application/json; charset=utf-8");
    });

    server_.Post("/api/twir/disconnect", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        twirSync_.Disconnect();
        res.set_content(R"({"status":"ok"})", "application/json; charset=utf-8");
    });

    server_.Get("/api/twir/callback", [this](const httplib::Request& req, httplib::Response& res) {
        std::string code = req.has_param("code") ? req.get_param_value("code") : "";
        std::string state = req.has_param("state") ? req.get_param_value("state") : "";
        std::string oauthErr = req.has_param("error") ? req.get_param_value("error") : "";

        bool ok = false;
        std::string msg;
        if (!oauthErr.empty()) {
            msg = "Авторизация отменена: " + oauthErr;
        } else {
            auto result = twirSync_.HandleOAuthCallback(code, state);
            ok = result.first;
            msg = result.second;
            if (ok) {
                twirSync_.ForceResync(mediaController_.GetState());
            }
        }

        std::string color = ok ? "#3fb950" : "#f85149";
        std::string title = ok ? "Twir подключён" : "Ошибка подключения Twir";
        std::string html =
            "<!DOCTYPE html><html lang='ru'><head><meta charset='UTF-8'><title>" + title + "</title>"
            "<style>body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;"
            "background:#0d1016;color:#f0f3f8;font-family:'Segoe UI',system-ui,sans-serif;}"
            ".card{background:#181c24;border:1px solid rgba(255,255,255,0.12);border-radius:16px;"
            "padding:28px 34px;text-align:center;max-width:420px;box-shadow:0 20px 44px rgba(0,0,0,0.5);}"
            "h1{margin:0 0 10px;font-size:20px;color:" + color + ";}"
            "p{margin:0;color:rgba(255,255,255,0.75);font-size:14px;line-height:1.5;}</style></head>"
            "<body><div class='card'><h1>" + title + "</h1><p>" + EscapeHtml(msg) +
            "<br>Эту вкладку можно закрыть.</p></div></body></html>";

        res.set_header("Cache-Control", "no-store");
        res.status = ok ? 200 : 400;
        res.set_content(html, "text/html; charset=utf-8");
    });

    // Server-Sent Events stream for instant updates
    server_.Get("/api/events", [this](const httplib::Request&, httplib::Response& res) {
        AddCorsHeaders(res);
        res.set_header("Cache-Control", "no-cache");
        res.set_header("Connection", "keep-alive");
        res.set_header("X-Accel-Buffering", "no");

        auto sentInitial = std::make_shared<bool>(false);
        auto lastSeq = std::make_shared<uint64_t>(0);

        res.set_chunked_content_provider(
            "text/event-stream",
            [this, sentInitial, lastSeq](size_t, httplib::DataSink& sink) {
                if (!*sentInitial) {
                    *sentInitial = true;
                    std::string initMsg =
                        "event: settings\ndata: " + settingsStore_.Get().ToJson().dump() + "\n\n" +
                        "event: state\ndata: " + mediaController_.GetState().ToJson().dump() + "\n\n";
                    if (!sink.write(initMsg.data(), initMsg.size())) return false;
                    return true;
                }
                std::string chunk;
                if (!hub_.WaitNext(*lastSeq, chunk, 15000)) {
                    return false;
                }
                return sink.write(chunk.data(), chunk.size());
            }
        );
    });
}

void HttpServer::Start(const std::string& dataDirUtf8, int port) {
    if (running_.load()) return;
    port_ = port;
    SetupRoutes(dataDirUtf8);

    if (!server_.bind_to_port("127.0.0.1", port)) {
        std::lock_guard<std::mutex> lock(errorMutex_);
        lastError_ = "Порт " + std::to_string(port) + " уже занят другим приложением";
        running_ = false;
        return;
    }

    {
        std::lock_guard<std::mutex> lock(errorMutex_);
        lastError_.clear();
    }
    running_ = true;
    thread_ = std::thread([this]() {
        server_.listen_after_bind();
        running_ = false;
    });
}

void HttpServer::Stop() {
    hub_.Shutdown();
    server_.stop();
    if (thread_.joinable()) {
        thread_.join();
    }
    running_ = false;
}

void HttpServer::BroadcastState(const MediaState& state) {
    hub_.Publish("state", state.ToJson().dump());
}

void HttpServer::BroadcastSettings(const Settings& settings) {
    hub_.Publish("settings", settings.ToJson().dump());
}

void HttpServer::BroadcastTest() {
    json payload = {{"ts", std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::system_clock::now().time_since_epoch())
                               .count()}};
    hub_.Publish("test", payload.dump());
}

std::string HttpServer::LastError() const {
    std::lock_guard<std::mutex> lock(errorMutex_);
    return lastError_;
}

} // namespace obs_music_dock
