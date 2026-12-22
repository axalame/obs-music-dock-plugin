#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "json.hpp"
#include "settings.h"

namespace obs_music_dock {

using json = nlohmann::json;

struct AppInfo {
    std::string id;
    std::string name;
    bool playing = false;
    bool blacklisted = false;
};

struct MediaState {
    std::string trackKey;
    std::string title;
    std::string artist;
    std::string album;
    std::string app;
    std::string appName;
    std::string status = "Stopped"; // Playing | Paused | Stopped
    int64_t positionMs = 0;
    int64_t durationMs = 0;
    int64_t sampledAtMs = 0;
    uint64_t artVersion = 0;
    bool hasArt = false;
    std::string accentColor = "#ff4757";
    std::vector<AppInfo> availableApps;

    json ToJson() const;
    bool VisuallyEquals(const MediaState& other) const;
};

struct ArtData {
    std::vector<uint8_t> bytes;
    std::string mime = "image/jpeg";
    uint64_t version = 0;
};

class MediaController {
public:
    using StateListener = std::function<void(const MediaState&)>;

    explicit MediaController(SettingsStore& settingsStore);
    ~MediaController();

    MediaController(const MediaController&) = delete;
    MediaController& operator=(const MediaController&) = delete;

    void Start();
    void Stop();

    void SetListener(StateListener listener);
    void SendCommand(const std::string& command);
    void RequestRefresh();

    MediaState GetState() const;
    ArtData GetArt() const;

private:
    void WorkerLoop();
    void WakeWorker();
    std::string DrainPendingCommand();

    SettingsStore& settingsStore_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> refreshRequested_{false};
    std::thread worker_;

    std::mutex wakeMutex_;
    std::condition_variable wakeCv_;
    std::deque<std::string> pendingCommands_;

    mutable std::mutex stateMutex_;
    MediaState state_;
    ArtData art_;
    std::string cachedArtTrackKey_;
    uint64_t lastArtHash_ = 0;
    uint64_t prevTrackArtHash_ = 0;
    int artRetryCount_ = 0;
    StateListener listener_;
};

} // namespace obs_music_dock
