#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "httplib.h"
#include "media_controller.h"
#include "settings.h"
#include "twir_sync.h"

namespace obs_music_dock {

class EventHub {
public:
    void Publish(const std::string& eventName, const std::string& jsonPayload);
    void Shutdown();

    // Blocks until a newer sequence than lastSeq arrives, timeout expires, or Shutdown() is called.
    // Returns false when shutting down.
    bool WaitNext(uint64_t& lastSeq, std::string& outFormattedSse, int timeoutMs = 15000);

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    uint64_t seq_ = 0;
    std::string lastEvent_;
    bool shuttingDown_ = false;
};

class HttpServer {
public:
    HttpServer(SettingsStore& settingsStore, MediaController& mediaController, TwirSync& twirSync);
    ~HttpServer();

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    void Start(const std::string& dataDirUtf8, int port);
    void Stop();

    void BroadcastState(const MediaState& state);
    void BroadcastSettings(const Settings& settings);
    void BroadcastTest();

    bool IsRunning() const { return running_.load(); }
    int Port() const { return port_.load(); }
    std::string LastError() const;

private:
    void SetupRoutes(const std::string& dataDirUtf8);

    SettingsStore& settingsStore_;
    MediaController& mediaController_;
    TwirSync& twirSync_;
    EventHub hub_;

    httplib::Server server_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<int> port_{18789};

    mutable std::mutex errorMutex_;
    std::string lastError_;
};

} // namespace obs_music_dock
