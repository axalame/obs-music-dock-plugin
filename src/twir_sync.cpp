#include "twir_sync.h"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>

namespace obs_music_dock {

namespace {

constexpr const wchar_t* kTwirHost = L"twir.app";
constexpr const char* kTwirResource = "https://twir.app/api";
constexpr const char* kTwirScope = "variables:read variables:edit";
constexpr const char* kVarDescription = "Current track synced from OBS Music Dock";

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

int64_t UnixNowSec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::string UrlEncode(const std::string& value) {
    std::ostringstream out;
    out.fill('0');
    out << std::hex << std::uppercase;
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out << static_cast<char>(c);
        } else {
            out << '%' << std::setw(2) << static_cast<int>(c);
        }
    }
    return out.str();
}

std::string Base64UrlEncode(const std::vector<uint8_t>& data) {
    static constexpr const char* kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((data.size() * 4 + 2) / 3);
    size_t i = 0;
    while (i < data.size()) {
        uint32_t octetA = i < data.size() ? data[i++] : 0;
        size_t rem = data.size() - (i - 1);
        uint32_t octetB = i < data.size() ? data[i++] : 0;
        uint32_t octetC = i < data.size() ? data[i++] : 0;
        uint32_t triple = (octetA << 16) | (octetB << 8) | octetC;

        out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
        if (rem >= 2) out.push_back(kAlphabet[(triple >> 6) & 0x3F]);
        if (rem >= 3) out.push_back(kAlphabet[triple & 0x3F]);
    }
    return out;
}

std::string GenerateRandomUrlSafe(size_t numBytes) {
    std::vector<uint8_t> buf(numBytes);
    BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(buf.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return Base64UrlEncode(buf);
}

std::string Sha256Base64Url(const std::string& input) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<uint8_t> digest(32);

    if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
        if (BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0))) {
            BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                           static_cast<ULONG>(input.size()), 0);
            BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0);
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return Base64UrlEncode(digest);
}

void ReplaceAll(std::string& str, const std::string& from, const std::string& to) {
    if (from.empty()) return;
    size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.size(), to);
        pos += to.size();
    }
}

struct HttpResult {
    int statusCode = 0;
    std::string body;
    std::string error;
};

HttpResult WinHttpRequest(
    const wchar_t* method,
    const std::string& pathUtf8,
    const std::string& body,
    const std::string& contentType,
    const std::string& bearerToken = ""
) {
    HttpResult res;
    HINTERNET session = WinHttpOpen(
        L"OBS-Music-Dock/2.2",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!session) {
        res.error = "WinHttpOpen failed";
        return res;
    }

    WinHttpSetTimeouts(session, 5000, 5000, 8000, 10000);

    HINTERNET conn = WinHttpConnect(session, kTwirHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!conn) {
        WinHttpCloseHandle(session);
        res.error = "WinHttpConnect failed";
        return res;
    }

    std::wstring pathW = Utf8ToWide(pathUtf8);
    HINTERNET req = WinHttpOpenRequest(
        conn,
        method,
        pathW.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!req) {
        WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session);
        res.error = "WinHttpOpenRequest failed";
        return res;
    }

    // Never follow redirects on OAuth/API calls
    DWORD noRedirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &noRedirect, sizeof(noRedirect));

    std::wstring headers;
    headers += L"Accept: application/json\r\n";
    if (!contentType.empty()) {
        headers += L"Content-Type: " + Utf8ToWide(contentType) + L"\r\n";
    }
    if (!bearerToken.empty()) {
        headers += L"Authorization: Bearer " + Utf8ToWide(bearerToken) + L"\r\n";
    }

    BOOL ok = WinHttpSendRequest(
        req,
        headers.c_str(),
        static_cast<DWORD>(headers.size()),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0
    );
    if (!ok || !WinHttpReceiveResponse(req, nullptr)) {
        res.error = "Ошибка сети при обращении к twir.app";
        WinHttpCloseHandle(req);
        WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session);
        return res;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(
        req,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX
    );
    res.statusCode = static_cast<int>(status);

    DWORD avail = 0;
    do {
        avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail)) break;
        if (avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (WinHttpReadData(req, chunk.data(), avail, &read) && read > 0) {
            chunk.resize(read);
            res.body += chunk;
        }
    } while (avail > 0);

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return res;
}

} // namespace

json TwirStatus::ToJson() const {
    return json{
        {"connected", connected},
        {"statusText", statusText},
        {"lastSyncedText", lastSyncedText},
        {"lastError", lastError},
        {"variableName", variableName},
    };
}

TwirSync::TwirSync(SettingsStore& settingsStore) : settingsStore_(settingsStore) {}

TwirSync::~TwirSync() {
    Stop();
}

std::string TwirSync::FormatTrackText(const MediaState& state, const Settings& settings) {
    if (state.title.empty() || state.status != "Playing") {
        std::string paused = settings.twirPausedText.empty() ? "Сейчас ничего не играет" : settings.twirPausedText;
        if (paused.size() > 500) paused.resize(500);
        return paused;
    }

    std::string out = settings.twirFormat.empty() ? "{artist} — {title}" : settings.twirFormat;
    if (state.artist.empty()) {
        // Avoid dangling separator when a track has no artist metadata
        ReplaceAll(out, "{artist} — ", "");
        ReplaceAll(out, "{artist} - ", "");
        ReplaceAll(out, "{artist}", "");
    } else {
        ReplaceAll(out, "{artist}", state.artist);
    }
    ReplaceAll(out, "{title}", state.title);
    ReplaceAll(out, "{album}", state.album);
    ReplaceAll(out, "{app}", state.appName);

    if (out.size() > 500) out.resize(500); // Twir variable maxLength = 500
    return out;
}

void TwirSync::LoadAuth(const std::string& utf8ConfigDir) {
    std::lock_guard<std::mutex> lock(authMutex_);
    configDirUtf8_ = utf8ConfigDir;
    if (configDirUtf8_.empty()) return;

    std::filesystem::path filePath = std::filesystem::path(Utf8ToWide(configDirUtf8_)) / L"twir_auth.json";
    std::error_code ec;
    if (!std::filesystem::exists(filePath, ec)) return;

    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return;
    try {
        json j = json::parse(in);
        tokens_.accessToken = j.value("accessToken", "");
        tokens_.refreshToken = j.value("refreshToken", "");
        tokens_.expiresAtSec = j.value("expiresAtSec", int64_t{0});
        tokens_.variableId = j.value("variableId", "");
        tokens_.variableName = j.value("variableName", "");
        tokens_.clientId = j.value("clientId", "");
    } catch (...) {
        tokens_ = AuthTokens{};
    }

    bool connected = !tokens_.refreshToken.empty() || !tokens_.accessToken.empty();
    SetStatus(connected, connected ? "Подключён" : "Не подключён");
}

void TwirSync::SaveAuthLocked() const {
    if (configDirUtf8_.empty()) return;
    std::filesystem::path dirPath(Utf8ToWide(configDirUtf8_));
    std::error_code ec;
    std::filesystem::create_directories(dirPath, ec);

    std::filesystem::path finalPath = dirPath / L"twir_auth.json";
    std::filesystem::path tmpPath = dirPath / L"twir_auth.json.tmp";

    json j{
        {"accessToken", tokens_.accessToken},
        {"refreshToken", tokens_.refreshToken},
        {"expiresAtSec", tokens_.expiresAtSec},
        {"variableId", tokens_.variableId},
        {"variableName", tokens_.variableName},
        {"clientId", tokens_.clientId},
    };
    std::string payload = j.dump(2);

    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out.good()) return;
    }
    MoveFileExW(tmpPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void TwirSync::ClearAuthLocked() {
    tokens_ = AuthTokens{};
    if (!configDirUtf8_.empty()) {
        std::filesystem::path filePath = std::filesystem::path(Utf8ToWide(configDirUtf8_)) / L"twir_auth.json";
        std::error_code ec;
        std::filesystem::remove(filePath, ec);
    }
}

void TwirSync::Start() {
    if (worker_.joinable()) return;
    stop_ = false;
    worker_ = std::thread(&TwirSync::WorkerLoop, this);
}

void TwirSync::Stop() {
    stop_ = true;
    queueCv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void TwirSync::SetStatusListener(StatusListener listener) {
    std::lock_guard<std::mutex> lock(statusMutex_);
    statusListener_ = std::move(listener);
}

void TwirSync::SetStatus(bool connected, const std::string& text, const std::string& error, const std::string& synced) {
    StatusListener cb;
    TwirStatus snapshot;
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        status_.connected = connected;
        status_.statusText = text;
        status_.lastError = error;
        status_.variableName = settingsStore_.Get().twirVariableName;
        if (!synced.empty()) status_.lastSyncedText = synced;
        else if (!connected) status_.lastSyncedText.clear();
        snapshot = status_;
        cb = statusListener_;
    }
    if (cb) cb(snapshot);
}

TwirStatus TwirSync::GetStatus() const {
    std::lock_guard<std::mutex> lock(statusMutex_);
    return status_;
}

std::string TwirSync::BeginOAuthFlow(int localPort) {
    Settings s = settingsStore_.Get();
    std::string verifier = GenerateRandomUrlSafe(48); // 64 url-safe chars
    std::string challenge = Sha256Base64Url(verifier);
    std::string state = GenerateRandomUrlSafe(24);
    std::string redirectUri = "http://127.0.0.1:" + std::to_string(localPort) + "/api/twir/callback";

    {
        std::lock_guard<std::mutex> lock(authMutex_);
        pendingState_ = state;
        pendingVerifier_ = verifier;
        pendingRedirectUri_ = redirectUri;
        pendingClientId_ = s.twirClientId;
    }

    return "https://twir.app/api/oauth/authorize?response_type=code"
           "&client_id=" + UrlEncode(s.twirClientId) +
           "&redirect_uri=" + UrlEncode(redirectUri) +
           "&scope=" + UrlEncode(kTwirScope) +
           "&resource=" + UrlEncode(kTwirResource) +
           "&state=" + UrlEncode(state) +
           "&code_challenge=" + UrlEncode(challenge) +
           "&code_challenge_method=S256";
}

std::pair<bool, std::string> TwirSync::HandleOAuthCallback(const std::string& code, const std::string& state) {
    std::string verifier;
    std::string redirectUri;
    std::string clientId;
    {
        std::lock_guard<std::mutex> lock(authMutex_);
        if (pendingState_.empty() || state != pendingState_ || code.empty()) {
            pendingState_.clear();
            pendingVerifier_.clear();
            return {false, "Недействительный или устаревший state авторизации."};
        }
        verifier = std::move(pendingVerifier_);
        redirectUri = std::move(pendingRedirectUri_);
        clientId = std::move(pendingClientId_);
        pendingState_.clear();
    }

    std::string form =
        "grant_type=authorization_code"
        "&client_id=" + UrlEncode(clientId) +
        "&code=" + UrlEncode(code) +
        "&redirect_uri=" + UrlEncode(redirectUri) +
        "&code_verifier=" + UrlEncode(verifier) +
        "&resource=" + UrlEncode(kTwirResource);

    HttpResult res = WinHttpRequest(L"POST", "/api/oauth/token", form, "application/x-www-form-urlencoded");
    if (res.statusCode < 200 || res.statusCode >= 300) {
        std::string err = res.error.empty() ? ("Twir OAuth HTTP " + std::to_string(res.statusCode)) : res.error;
        SetStatus(false, "Ошибка входа", err);
        return {false, err};
    }

    try {
        json j = json::parse(res.body);
        std::string access = j.value("access_token", "");
        std::string refresh = j.value("refresh_token", "");
        int64_t expiresIn = j.value("expires_in", int64_t{3600});
        if (access.empty()) {
            return {false, "Twir не вернул access_token."};
        }

        std::lock_guard<std::mutex> lock(authMutex_);
        tokens_.accessToken = std::move(access);
        tokens_.refreshToken = std::move(refresh);
        tokens_.expiresAtSec = UnixNowSec() + expiresIn;
        tokens_.clientId = clientId;
        tokens_.variableId.clear();
        SaveAuthLocked();
    } catch (...) {
        return {false, "Не удалось разобрать ответ Twir OAuth."};
    }

    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        lastSyncedText_.clear();
        forceSync_ = true;
    }
    SetStatus(true, "Подключён");
    return {true, "Twir успешно подключён!"};
}

void TwirSync::Disconnect() {
    std::string tokenToRevoke;
    std::string clientId;
    {
        std::lock_guard<std::mutex> lock(authMutex_);
        tokenToRevoke = tokens_.refreshToken.empty() ? tokens_.accessToken : tokens_.refreshToken;
        clientId = tokens_.clientId.empty() ? settingsStore_.Get().twirClientId : tokens_.clientId;
        ClearAuthLocked();
    }
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        lastSyncedText_.clear();
        hasPendingSync_ = false;
    }
    SetStatus(false, "Не подключён");

    if (!tokenToRevoke.empty() && !clientId.empty()) {
        std::string form = "client_id=" + UrlEncode(clientId) + "&token=" + UrlEncode(tokenToRevoke);
        WinHttpRequest(L"POST", "/api/oauth/revoke", form, "application/x-www-form-urlencoded");
    }
}

void TwirSync::NotifyMediaState(const MediaState& state) {
    Settings s = settingsStore_.Get();
    if (!s.twirEnabled) return;
    std::string text = FormatTrackText(state, s);

    std::lock_guard<std::mutex> lock(queueMutex_);
    if (!forceSync_ && text == lastSyncedText_) return;
    pendingText_ = std::move(text);
    hasPendingSync_ = true;
    queueCv_.notify_all();
}

void TwirSync::ForceResync(const MediaState& state) {
    Settings s = settingsStore_.Get();
    std::string text = FormatTrackText(state, s);
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        pendingText_ = std::move(text);
        forceSync_ = true;
        hasPendingSync_ = true;
    }
    queueCv_.notify_all();
}

void TwirSync::WorkerLoop() {
    while (!stop_) {
        std::string text;
        bool forced = false;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueCv_.wait(lock, [this]() { return stop_.load() || hasPendingSync_; });
            if (stop_) break;
            text = std::move(pendingText_);
            forced = forceSync_;
            forceSync_ = false;
            hasPendingSync_ = false;
        }

        Settings s = settingsStore_.Get();
        if (!s.twirEnabled && !forced) continue;

        {
            std::lock_guard<std::mutex> lock(authMutex_);
            if (tokens_.accessToken.empty() && tokens_.refreshToken.empty()) continue;
        }

        SyncTextInternal(text, s);
    }
}

bool TwirSync::RefreshTokenRequest(AuthTokens& tokens, const std::string& clientId) {
    if (tokens.refreshToken.empty() || clientId.empty()) return false;
    std::string form =
        "grant_type=refresh_token"
        "&client_id=" + UrlEncode(clientId) +
        "&refresh_token=" + UrlEncode(tokens.refreshToken);

    HttpResult res = WinHttpRequest(L"POST", "/api/oauth/token", form, "application/x-www-form-urlencoded");
    if (res.statusCode < 200 || res.statusCode >= 300) return false;

    try {
        json j = json::parse(res.body);
        std::string newAccess = j.value("access_token", "");
        std::string newRefresh = j.value("refresh_token", "");
        int64_t expiresIn = j.value("expires_in", int64_t{3600});
        if (newAccess.empty()) return false;

        tokens.accessToken = std::move(newAccess);
        if (!newRefresh.empty()) tokens.refreshToken = std::move(newRefresh);
        tokens.expiresAtSec = UnixNowSec() + expiresIn;
        return true;
    } catch (...) {
        return false;
    }
}

bool TwirSync::EnsureAccessToken(AuthTokens& tokens, const std::string& fallbackClientId) {
    if (!tokens.accessToken.empty() && tokens.expiresAtSec > UnixNowSec() + 120) {
        return true;
    }
    std::string cid = tokens.clientId.empty() ? fallbackClientId : tokens.clientId;
    if (RefreshTokenRequest(tokens, cid)) {
        std::lock_guard<std::mutex> lock(authMutex_);
        tokens_ = tokens;
        SaveAuthLocked();
        return true;
    }
    return false;
}

bool TwirSync::EnsureVariableId(AuthTokens& tokens, const std::string& varName) {
    if (!tokens.variableId.empty() && tokens.variableName == varName) return true;

    HttpResult listRes = WinHttpRequest(L"GET", "/api/v1/variables", "", "", tokens.accessToken);
    if (listRes.statusCode >= 200 && listRes.statusCode < 300) {
        try {
            json j = json::parse(listRes.body);
            if (j.contains("data") && j["data"].is_array()) {
                for (const auto& item : j["data"]) {
                    if (item.value("name", "") == varName) {
                        tokens.variableId = item.value("id", "");
                        tokens.variableName = varName;
                        if (!tokens.variableId.empty()) {
                            std::lock_guard<std::mutex> lock(authMutex_);
                            tokens_ = tokens;
                            SaveAuthLocked();
                            return true;
                        }
                    }
                }
            }
        } catch (...) {
        }
    }

    json body{
        {"name", varName},
        {"description", kVarDescription},
        {"type", "TEXT"},
        {"eval_value", ""},
        {"response", settingsStore_.Get().twirPausedText},
        {"script_language", "JAVASCRIPT"},
    };
    HttpResult createRes = WinHttpRequest(L"POST", "/api/v1/variables", body.dump(), "application/json", tokens.accessToken);
    if (createRes.statusCode >= 200 && createRes.statusCode < 300) {
        try {
            json j = json::parse(createRes.body);
            if (j.contains("data") && j["data"].is_object()) {
                tokens.variableId = j["data"].value("id", "");
                tokens.variableName = varName;
                if (!tokens.variableId.empty()) {
                    std::lock_guard<std::mutex> lock(authMutex_);
                    tokens_ = tokens;
                    SaveAuthLocked();
                    return true;
                }
            }
        } catch (...) {
        }
    }
    return false;
}

bool TwirSync::PatchVariable(
    const AuthTokens& tokens,
    const std::string& varName,
    const std::string& text,
    int& outHttpStatus
) {
    json body{
        {"name", varName},
        {"description", kVarDescription},
        {"type", "TEXT"},
        {"eval_value", ""},
        {"response", text},
        {"script_language", nullptr},
    };
    std::string path = "/api/v1/variables/" + tokens.variableId;
    HttpResult res = WinHttpRequest(L"PATCH", path, body.dump(), "application/json", tokens.accessToken);
    outHttpStatus = res.statusCode;
    return res.statusCode >= 200 && res.statusCode < 300;
}

void TwirSync::SyncTextInternal(const std::string& text, const Settings& settings) {
    std::string varName = settings.twirVariableName.empty() ? "current_track" : settings.twirVariableName;

    AuthTokens local;
    {
        std::lock_guard<std::mutex> lock(authMutex_);
        local = tokens_;
    }

    if (!EnsureAccessToken(local, settings.twirClientId)) {
        SetStatus(false, "Нужен повторный вход", "Токен Twir истёк");
        return;
    }

    if (!EnsureVariableId(local, varName)) {
        SetStatus(true, "Ошибка переменной", "Не удалось найти/создать переменную " + varName);
        return;
    }

    int httpStatus = 0;
    bool ok = PatchVariable(local, varName, text, httpStatus);
    if (!ok && httpStatus == 401) {
        std::string cid = local.clientId.empty() ? settings.twirClientId : local.clientId;
        if (RefreshTokenRequest(local, cid)) {
            {
                std::lock_guard<std::mutex> lock(authMutex_);
                tokens_ = local;
                SaveAuthLocked();
            }
            ok = PatchVariable(local, varName, text, httpStatus);
        }
    } else if (!ok && httpStatus == 404) {
        local.variableId.clear();
        if (EnsureVariableId(local, varName)) {
            ok = PatchVariable(local, varName, text, httpStatus);
        }
    }

    if (ok) {
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            lastSyncedText_ = text;
        }
        SetStatus(true, "Синхронизировано", "", text);
    } else {
        SetStatus(true, "Ошибка синхронизации", "HTTP " + std::to_string(httpStatus));
    }
}

} // namespace obs_music_dock
