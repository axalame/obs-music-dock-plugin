#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "json.hpp"
#include "media_controller.h"
#include "settings.h"

namespace obs_music_dock {

using json = nlohmann::json;

struct TwirStatus {
    bool connected = false;
    std::string statusText = "Не подключён";
    std::string lastSyncedText;
    std::string lastError;
    std::string variableName;

    json ToJson() const;
};

class TwirSync {
public:
    using StatusListener = std::function<void(const TwirStatus&)>;

    explicit TwirSync(SettingsStore& settingsStore);
    ~TwirSync();

    TwirSync(const TwirSync&) = delete;
    TwirSync& operator=(const TwirSync&) = delete;

    void LoadAuth(const std::string& utf8ConfigDir);
    void Start();
    void Stop();

    void SetStatusListener(StatusListener listener);

    // Starts a fresh PKCE authorization attempt and returns the browser URL to open.
    std::string BeginOAuthFlow(int localPort);

    // Handles GET /api/twir/callback?code=...&state=... (returns {ok, message}).
    std::pair<bool, std::string> HandleOAuthCallback(const std::string& code, const std::string& state);

    // Revokes stored token and clears local twir_auth.json.
    void Disconnect();

    // Queues a track update for background sync (non-blocking, deduplicated).
    void NotifyMediaState(const MediaState& state);
    void ForceResync(const MediaState& state);

    TwirStatus GetStatus() const;

    static std::string FormatTrackText(const MediaState& state, const Settings& settings);

private:
    struct AuthTokens {
        std::string accessToken;
        std::string refreshToken;
        int64_t expiresAtSec = 0;
        std::string variableId;
        std::string variableName;
        std::string clientId;
    };

    void SaveAuthLocked() const;
    void ClearAuthLocked();
    void WorkerLoop();
    void SyncTextInternal(const std::string& text, const Settings& settings);
    bool EnsureAccessToken(AuthTokens& tokens, const std::string& fallbackClientId);
    bool RefreshTokenRequest(AuthTokens& tokens, const std::string& clientId);
    bool EnsureVariableId(AuthTokens& tokens, const std::string& varName);
    bool PatchVariable(const AuthTokens& tokens, const std::string& varName, const std::string& text, int& outHttpStatus);
    void SetStatus(bool connected, const std::string& text, const std::string& error = "", const std::string& synced = "");

    SettingsStore& settingsStore_;
    std::string configDirUtf8_;

    mutable std::mutex authMutex_;
    AuthTokens tokens_;

    // Pending PKCE session
    std::string pendingState_;
    std::string pendingVerifier_;
    std::string pendingRedirectUri_;
    std::string pendingClientId_;

    // Background worker queue
    std::atomic<bool> stop_{false};
    std::thread worker_;
    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    bool hasPendingSync_ = false;
    bool forceSync_ = false;
    std::string pendingText_;
    std::string lastSyncedText_;

    mutable std::mutex statusMutex_;
    TwirStatus status_;
    StatusListener statusListener_;
};

} // namespace obs_music_dock
