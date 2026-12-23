#include "settings.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace obs_music_dock {

namespace {

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool OneOf(const std::string& v, std::initializer_list<const char*> allowed) {
    for (const char* a : allowed) {
        if (v == a) return true;
    }
    return false;
}

template <typename T>
T ClampVal(T v, T lo, T hi) {
    return std::max(lo, std::min(hi, v));
}

bool IsHexChar(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

} // namespace

std::string SettingsStore::NormalizeHexColor(const std::string& input, const std::string& fallback) {
    std::string s = input;
    // Trim whitespace
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](unsigned char ch) { return !std::isspace(ch); }));
    s.erase(std::find_if(s.rbegin(), s.rend(), [](unsigned char ch) { return !std::isspace(ch); }).base(), s.end());
    if (!s.empty() && s[0] == '#') s.erase(s.begin());
    if (s.size() == 3 && IsHexChar(s[0]) && IsHexChar(s[1]) && IsHexChar(s[2])) {
        std::string expanded = "#";
        for (char c : s) {
            char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            expanded.push_back(lc);
            expanded.push_back(lc);
        }
        return expanded;
    }
    if (s.size() == 6 && std::all_of(s.begin(), s.end(), IsHexChar)) {
        return "#" + ToLowerAscii(s);
    }
    return fallback;
}

std::string SettingsStore::FriendlyAppName(const std::string& appId) {
    if (appId.empty()) return "Unknown";
    std::string low = ToLowerAscii(appId);
    if (low.find("spotify") != std::string::npos) return "Spotify";
    if (low.find("yandex") != std::string::npos && low.find("music") != std::string::npos) return "Яндекс Музыка";
    if (low.find("yandex") != std::string::npos) return "Yandex Browser";
    if (low.find("chrome") != std::string::npos) return "Chrome";
    if (low.find("msedge") != std::string::npos || low.find("edge") != std::string::npos) return "Edge";
    if (low.find("firefox") != std::string::npos) return "Firefox";
    if (low.find("opera") != std::string::npos) return "Opera";
    if (low.find("brave") != std::string::npos) return "Brave";
    if (low.find("telegram") != std::string::npos) return "Telegram";
    if (low.find("discord") != std::string::npos) return "Discord";
    if (low.find("vlc") != std::string::npos) return "VLC";
    if (low.find("aimp") != std::string::npos) return "AIMP";
    if (low.find("foobar") != std::string::npos) return "foobar2000";
    if (low.find("apple") != std::string::npos && low.find("music") != std::string::npos) return "Apple Music";
    if (low.find("itunes") != std::string::npos) return "iTunes";
    if (low.find("tidal") != std::string::npos) return "TIDAL";
    if (low.find("deezer") != std::string::npos) return "Deezer";
    if (low.find("vk") != std::string::npos && low.find("music") != std::string::npos) return "VK Музыка";
    if (low.find("zunemusic") != std::string::npos) return "Windows Media Player";
    if (low.find("mpv") != std::string::npos) return "mpv";
    if (low.find("potplayer") != std::string::npos) return "PotPlayer";

    // Fallback: strip ".exe" or package suffix after "!"
    size_t bang = appId.rfind('!');
    std::string label = (bang != std::string::npos && bang + 1 < appId.size()) ? appId.substr(bang + 1) : appId;
    size_t dotExe = ToLowerAscii(label).rfind(".exe");
    if (dotExe != std::string::npos && dotExe + 4 == label.size()) {
        label.resize(dotExe);
    }
    size_t underscore = label.find('_');
    if (bang == std::string::npos && underscore != std::string::npos && underscore > 2) {
        label.resize(underscore);
    }
    return label.empty() ? appId : label;
}

json Settings::ToJson() const {
    return json{
        {"source", source},
        {"blacklist", blacklist},
        {"theme", theme},
        {"corner", corner},
        {"marginX", marginX},
        {"marginY", marginY},
        {"scale", scale},
        {"width", width},
        {"bgColor", bgColor},
        {"opacity", opacity},
        {"brightness", brightness},
        {"borderRadius", borderRadius},
        {"autoAccent", autoAccent},
        {"accentColor", accentColor},
        {"ambilight", ambilight},
        {"showEqualizer", showEqualizer},
        {"showProgress", showProgress},
        {"autoShow", autoShow},
        {"showDuration", showDuration},
        {"animationDir", animationDir},
        {"trackChangeAnim", trackChangeAnim},
        {"port", port},
        {"twirEnabled", twirEnabled},
        {"twirVariableName", twirVariableName},
        {"twirFormat", twirFormat},
        {"twirPausedText", twirPausedText},
        {"twirClientId", twirClientId},
    };
}

void Settings::ApplyPatch(const json& patch) {
    if (!patch.is_object()) return;

    if (patch.contains("source") && patch["source"].is_string()) {
        std::string s = patch["source"].get<std::string>();
        source = s.empty() ? "auto" : s;
    }

    if (patch.contains("blacklist") && patch["blacklist"].is_array()) {
        std::vector<std::string> clean;
        for (const auto& item : patch["blacklist"]) {
            if (!item.is_string()) continue;
            std::string id = item.get<std::string>();
            if (id.empty()) continue;
            if (std::find(clean.begin(), clean.end(), id) == clean.end()) {
                clean.push_back(std::move(id));
            }
        }
        blacklist = std::move(clean);
    }

    if (patch.contains("theme") && patch["theme"].is_string()) {
        std::string t = ToLowerAscii(patch["theme"].get<std::string>());
        if (OneOf(t, {"aura", "vinyl", "minimal", "pill", "card", "bar", "backdrop", "float"})) theme = t;
    }

    if (patch.contains("corner") && patch["corner"].is_string()) {
        std::string c = ToLowerAscii(patch["corner"].get<std::string>());
        if (OneOf(c, {"bl", "br", "tl", "tr"})) corner = c;
    }

    if (patch.contains("marginX") && patch["marginX"].is_number()) {
        marginX = ClampVal(patch["marginX"].get<int>(), 0, 400);
    }
    if (patch.contains("marginY") && patch["marginY"].is_number()) {
        marginY = ClampVal(patch["marginY"].get<int>(), 0, 400);
    }
    if (patch.contains("scale") && patch["scale"].is_number()) {
        double v = patch["scale"].get<double>();
        scale = std::round(ClampVal(v, 0.5, 2.0) * 100.0) / 100.0;
    }
    if (patch.contains("width") && patch["width"].is_number()) {
        width = ClampVal(patch["width"].get<int>(), 220, 800);
    }
    if (patch.contains("bgColor") && patch["bgColor"].is_string()) {
        bgColor = SettingsStore::NormalizeHexColor(patch["bgColor"].get<std::string>(), bgColor);
    }
    if (patch.contains("opacity") && patch["opacity"].is_number()) {
        opacity = ClampVal(patch["opacity"].get<int>(), 0, 100);
    }
    if (patch.contains("brightness") && patch["brightness"].is_number()) {
        brightness = ClampVal(patch["brightness"].get<int>(), 20, 150);
    }
    if (patch.contains("borderRadius") && patch["borderRadius"].is_number()) {
        borderRadius = ClampVal(patch["borderRadius"].get<int>(), 0, 60);
    }
    if (patch.contains("autoAccent") && patch["autoAccent"].is_boolean()) {
        autoAccent = patch["autoAccent"].get<bool>();
    }
    if (patch.contains("accentColor") && patch["accentColor"].is_string()) {
        accentColor = SettingsStore::NormalizeHexColor(patch["accentColor"].get<std::string>(), accentColor);
    } else if (patch.contains("barColor") && patch["barColor"].is_string()) {
        // Backwards compatibility with v1 settings.json
        accentColor = SettingsStore::NormalizeHexColor(patch["barColor"].get<std::string>(), accentColor);
    }
    if (patch.contains("ambilight") && patch["ambilight"].is_boolean()) {
        ambilight = patch["ambilight"].get<bool>();
    }
    if (patch.contains("showEqualizer") && patch["showEqualizer"].is_boolean()) {
        showEqualizer = patch["showEqualizer"].get<bool>();
    }
    if (patch.contains("showProgress") && patch["showProgress"].is_boolean()) {
        showProgress = patch["showProgress"].get<bool>();
    }
    if (patch.contains("autoShow") && patch["autoShow"].is_boolean()) {
        autoShow = patch["autoShow"].get<bool>();
    }
    if (patch.contains("showDuration") && patch["showDuration"].is_number()) {
        showDuration = ClampVal(patch["showDuration"].get<int>(), 0, 60);
    }
    if (patch.contains("animationDir") && patch["animationDir"].is_string()) {
        std::string d = ToLowerAscii(patch["animationDir"].get<std::string>());
        if (OneOf(d, {"auto", "left", "right", "bottom", "top"})) animationDir = d;
    }
    if (patch.contains("trackChangeAnim") && patch["trackChangeAnim"].is_boolean()) {
        trackChangeAnim = patch["trackChangeAnim"].get<bool>();
    }
    if (patch.contains("port") && patch["port"].is_number()) {
        port = ClampVal(patch["port"].get<int>(), 1024, 65535);
    }
    if (patch.contains("twirEnabled") && patch["twirEnabled"].is_boolean()) {
        twirEnabled = patch["twirEnabled"].get<bool>();
    }
    if (patch.contains("twirVariableName") && patch["twirVariableName"].is_string()) {
        std::string v = patch["twirVariableName"].get<std::string>();
        if (!v.empty() && v.size() <= 50) twirVariableName = v;
    }
    if (patch.contains("twirFormat") && patch["twirFormat"].is_string()) {
        std::string f = patch["twirFormat"].get<std::string>();
        if (!f.empty() && f.size() <= 200) twirFormat = f;
    }
    if (patch.contains("twirPausedText") && patch["twirPausedText"].is_string()) {
        std::string p = patch["twirPausedText"].get<std::string>();
        if (p.size() <= 200) twirPausedText = p;
    }
    if (patch.contains("twirClientId") && patch["twirClientId"].is_string()) {
        std::string cid = patch["twirClientId"].get<std::string>();
        if (!cid.empty() && cid.size() <= 128) twirClientId = cid;
    }
}

Settings Settings::FromJson(const json& data) {
    Settings s;
    s.ApplyPatch(data);
    return s;
}

bool Settings::IsBlacklisted(const std::string& appId) const {
    if (appId.empty() || blacklist.empty()) return false;
    std::string target = ToLowerAscii(appId);
    for (const auto& entry : blacklist) {
        if (ToLowerAscii(entry) == target) return true;
    }
    return false;
}

std::string SettingsStore::GetSettingsFilePathUtf8(const std::string& configDir) {
    if (configDir.empty()) return {};
    std::string sep = (configDir.back() == '\\' || configDir.back() == '/') ? "" : "/";
    return configDir + sep + "settings.json";
}

void SettingsStore::Load(const std::string& utf8ConfigDir) {
    std::lock_guard<std::mutex> lock(mutex_);
    configDirUtf8_ = utf8ConfigDir;
    std::string filePathUtf8 = GetSettingsFilePathUtf8(configDirUtf8_);
    if (filePathUtf8.empty()) return;

    std::filesystem::path filePath(Utf8ToWide(filePathUtf8));
    std::error_code ec;
    if (!std::filesystem::exists(filePath, ec)) return;

    std::ifstream file(filePath, std::ios::binary);
    if (!file.is_open()) return;

    try {
        json parsed = json::parse(file);
        settings_ = Settings::FromJson(parsed);
        version_++;
    } catch (...) {
        // Keep defaults if settings file is corrupted
    }
}

void SettingsStore::Save() const {
    std::string dirUtf8;
    std::string payload;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dirUtf8 = configDirUtf8_;
        payload = settings_.ToJson().dump(2);
    }
    if (dirUtf8.empty()) return;

    std::wstring dirWide = Utf8ToWide(dirUtf8);
    if (dirWide.empty()) return;

    std::error_code ec;
    std::filesystem::path dirPath(dirWide);
    std::filesystem::create_directories(dirPath, ec);

    std::filesystem::path finalPath = dirPath / L"settings.json";
    std::filesystem::path tmpPath = dirPath / L"settings.json.tmp";

    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out.good()) return;
    }

    MoveFileExW(tmpPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

Settings SettingsStore::Get() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return settings_;
}

Settings SettingsStore::Update(const json& patch, bool persist) {
    Settings snapshot;
    Listener cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        settings_.ApplyPatch(patch);
        version_++;
        snapshot = settings_;
        cb = listener_;
    }
    if (persist) Save();
    if (cb) cb(snapshot);
    return snapshot;
}

void SettingsStore::Set(const Settings& settings, bool persist) {
    Settings snapshot;
    Listener cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        settings_ = settings;
        version_++;
        snapshot = settings_;
        cb = listener_;
    }
    if (persist) Save();
    if (cb) cb(snapshot);
}

void SettingsStore::SetListener(Listener listener) {
    std::lock_guard<std::mutex> lock(mutex_);
    listener_ = std::move(listener);
}

uint64_t SettingsStore::Version() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return version_;
}

} // namespace obs_music_dock
