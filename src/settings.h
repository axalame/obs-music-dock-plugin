#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "json.hpp"

namespace obs_music_dock {

using json = nlohmann::json;

struct Settings {
    std::string source = "auto";
    std::vector<std::string> blacklist;

    // Appearance
    std::string theme = "aura";       // aura | vinyl | minimal | pill
    std::string corner = "bl";        // bl | br | tl | tr
    int marginX = 24;                 // px
    int marginY = 24;                 // px
    double scale = 1.0;               // 0.5 .. 2.0
    int width = 400;                  // 220 .. 800 px
    std::string bgColor = "#161b22";  // hex #rrggbb
    int opacity = 80;                 // 0 .. 100 %
    int brightness = 100;             // 20 .. 150 %
    int borderRadius = 20;            // 0 .. 50 px
    bool autoAccent = true;           // pick accent color from album art
    std::string accentColor = "#ff4757";
    bool ambilight = true;
    bool showEqualizer = true;
    bool showProgress = true;

    // Visibility & animation
    bool autoShow = true;
    int showDuration = 5;             // 0 = always, 3, 5, 10 (or 0..60)
    std::string animationDir = "auto";// auto | left | right | bottom | top
    bool trackChangeAnim = true;

    // Optional server port (default 18789)
    int port = 18789;

    // Twir chat command (!трек) integration (public OAuth PKCE client, no secret)
    bool twirEnabled = true;
    std::string twirVariableName = "current_track";
    std::string twirFormat = "{artist} — {title}";
    std::string twirPausedText = "Сейчас ничего не играет";
    std::string twirClientId = "yNkG6fO0iv0YeYYNc1IJn7WYYJgXJBMoFK4Me3nnIUc";

    json ToJson() const;
    void ApplyPatch(const json& patch);
    static Settings FromJson(const json& data);
    bool IsBlacklisted(const std::string& appId) const;
};

class SettingsStore {
public:
    using Listener = std::function<void(const Settings&)>;

    void Load(const std::string& utf8ConfigDir);
    void Save() const;

    Settings Get() const;
    Settings Update(const json& patch, bool persist = true);
    void Set(const Settings& settings, bool persist = true);
    void SetListener(Listener listener);

    uint64_t Version() const;

    static std::string NormalizeHexColor(const std::string& input, const std::string& fallback);
    static std::string FriendlyAppName(const std::string& appId);

private:
    static std::string GetSettingsFilePathUtf8(const std::string& configDir);

    mutable std::mutex mutex_;
    std::string configDirUtf8_;
    Settings settings_;
    uint64_t version_ = 1;
    Listener listener_;
};

} // namespace obs_music_dock
