#include "media_controller.h"

#include "accent_color.h"

#include <windows.h>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace obs_music_dock {

using namespace winrt;
using namespace Windows::Foundation;
using namespace Windows::Media::Control;
using namespace Windows::Storage::Streams;

namespace {

int64_t UnixNowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

uint64_t Fnv1a64(const std::vector<uint8_t>& data) {
    uint64_t hash = 14695981039346656037ULL;
    for (uint8_t b : data) {
        hash ^= b;
        hash *= 1099511628211ULL;
    }
    return hash;
}

uint64_t JsSafeHash(const std::vector<uint8_t>& data) {
    // Keep within JS Number.MAX_SAFE_INTEGER (53 bits) so JSON round-trips cleanly.
    uint64_t hash = Fnv1a64(data) & 0x001FFFFFFFFFFFFFULL;
    return hash == 0 ? 1ULL : hash;
}

int64_t TimeSpanToMs(TimeSpan ts) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(ts).count();
}

int64_t ComputeEstimatedPositionMs(
    const GlobalSystemMediaTransportControlsSessionTimelineProperties& timeline,
    bool isPlaying,
    int64_t& outDurationMs
) {
    int64_t startMs = TimeSpanToMs(timeline.StartTime());
    int64_t endMs = TimeSpanToMs(timeline.EndTime());
    int64_t rawPosMs = TimeSpanToMs(timeline.Position());
    int64_t durationMs = (endMs > startMs) ? (endMs - startMs) : 0;
    int64_t posMs = std::max<int64_t>(0, rawPosMs - startMs);

    if (durationMs > 0 && isPlaying) {
        auto lastUpdated = timeline.LastUpdatedTime();
        // Guard against unset/epoch timestamps
        if (lastUpdated.time_since_epoch().count() > 0) {
            auto delta = winrt::clock::now() - lastUpdated;
            int64_t deltaMs = std::chrono::duration_cast<std::chrono::milliseconds>(delta).count();
            if (deltaMs > 0 && deltaMs < 2 * 60 * 60 * 1000LL) {
                posMs += deltaMs;
            }
        }
    }

    if (durationMs > 0) {
        posMs = std::clamp<int64_t>(posMs, 0, durationMs);
    }
    outDurationMs = durationMs;
    return posMs;
}

GlobalSystemMediaTransportControlsSession PickSession(
    const GlobalSystemMediaTransportControlsSessionManager& manager,
    const std::vector<GlobalSystemMediaTransportControlsSession>& sessions,
    const Settings& settings
) {
    // 1. Explicit source selection
    if (settings.source != "auto" && !settings.source.empty()) {
        for (const auto& s : sessions) {
            if (to_string(s.SourceAppUserModelId()) == settings.source) {
                return s;
            }
        }
        return nullptr;
    }

    // 2. Smart Auto: skip blacklisted apps, prefer any session that is actively Playing
    GlobalSystemMediaTransportControlsSession firstAllowed = nullptr;
    for (const auto& s : sessions) {
        std::string id = to_string(s.SourceAppUserModelId());
        if (settings.IsBlacklisted(id)) continue;

        if (!firstAllowed) firstAllowed = s;

        auto playback = s.GetPlaybackInfo();
        if (playback && playback.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
            return s;
        }
    }

    // 3. Fallback to OS current session if not blacklisted
    auto current = manager.GetCurrentSession();
    if (current && !settings.IsBlacklisted(to_string(current.SourceAppUserModelId()))) {
        return current;
    }

    // 4. Otherwise first allowed session
    return firstAllowed;
}

bool SameApps(const std::vector<AppInfo>& a, const std::vector<AppInfo>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].id != b[i].id || a[i].playing != b[i].playing || a[i].blacklisted != b[i].blacklisted) {
            return false;
        }
    }
    return true;
}

std::vector<uint8_t> ReadThumbnailBytes(const IRandomAccessStreamReference& thumb) {
    if (!thumb) return {};
    auto stream = thumb.OpenReadAsync().get();
    if (!stream) return {};
    uint64_t rawSize = stream.Size();
    if (rawSize == 0 || rawSize > 8 * 1024 * 1024) return {}; // cap 8 MB

    uint32_t size = static_cast<uint32_t>(rawSize);
    Buffer buffer(size);
    stream.ReadAsync(buffer, size, InputStreamOptions::None).get();

    uint32_t readLen = buffer.Length();
    if (readLen == 0) return {};

    auto reader = DataReader::FromBuffer(buffer);
    std::vector<uint8_t> bytes(readLen);
    reader.ReadBytes(bytes);
    return bytes;
}

} // namespace

json MediaState::ToJson() const {
    json apps = json::array();
    for (const auto& appInfo : availableApps) {
        apps.push_back({
            {"id", appInfo.id},
            {"name", appInfo.name},
            {"playing", appInfo.playing},
            {"blacklisted", appInfo.blacklisted},
        });
    }
    return json{
        {"trackKey", trackKey},
        {"title", title},
        {"artist", artist},
        {"album", album},
        {"app", app},
        {"appName", appName},
        {"status", status},
        {"positionMs", positionMs},
        {"durationMs", durationMs},
        {"sampledAtMs", sampledAtMs},
        {"artVersion", artVersion},
        {"hasArt", hasArt},
        {"accentColor", accentColor},
        {"availableApps", std::move(apps)},
    };
}

bool MediaState::VisuallyEquals(const MediaState& other) const {
    if (trackKey != other.trackKey || status != other.status || app != other.app ||
        artVersion != other.artVersion || hasArt != other.hasArt ||
        accentColor != other.accentColor || durationMs != other.durationMs ||
        !SameApps(availableApps, other.availableApps)) {
        return false;
    }
    // Check if position drifted significantly (seek or track restart)
    int64_t elapsed = std::max<int64_t>(0, other.sampledAtMs - sampledAtMs);
    int64_t expectedPos = (status == "Playing") ? (positionMs + elapsed) : positionMs;
    return std::llabs(other.positionMs - expectedPos) < 1500;
}

MediaController::MediaController(SettingsStore& settingsStore) : settingsStore_(settingsStore) {}

MediaController::~MediaController() {
    Stop();
}

void MediaController::Start() {
    if (worker_.joinable()) return;
    stop_ = false;
    worker_ = std::thread(&MediaController::WorkerLoop, this);
}

void MediaController::Stop() {
    stop_ = true;
    WakeWorker();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void MediaController::SetListener(StateListener listener) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    listener_ = std::move(listener);
}

void MediaController::WakeWorker() {
    wakeCv_.notify_all();
}

void MediaController::RequestRefresh() {
    refreshRequested_ = true;
    WakeWorker();
}

void MediaController::SendCommand(const std::string& command) {
    if (command != "playpause" && command != "next" && command != "prev") return;
    {
        std::lock_guard<std::mutex> lock(wakeMutex_);
        pendingCommands_.push_back(command);
    }
    refreshRequested_ = true;
    WakeWorker();
}

std::string MediaController::DrainPendingCommand() {
    std::lock_guard<std::mutex> lock(wakeMutex_);
    if (pendingCommands_.empty()) return {};
    std::string cmd = std::move(pendingCommands_.front());
    pendingCommands_.pop_front();
    return cmd;
}

MediaState MediaController::GetState() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return state_;
}

ArtData MediaController::GetArt() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return art_;
}

void MediaController::WorkerLoop() {
    init_apartment(apartment_type::multi_threaded);

    GlobalSystemMediaTransportControlsSessionManager manager = nullptr;

    while (!stop_) {
        try {
            if (!manager) {
                manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            }

            Settings settings = settingsStore_.Get();
            std::vector<GlobalSystemMediaTransportControlsSession> sessions;
            if (manager) {
                auto winrtSessions = manager.GetSessions();
                sessions.reserve(winrtSessions.Size());
                for (auto&& s : winrtSessions) {
                    sessions.push_back(s);
                }
            }

            // Execute any queued media commands on this WinRT-initialized thread
            while (true) {
                std::string cmd = DrainPendingCommand();
                if (cmd.empty()) break;
                auto target = manager ? PickSession(manager, sessions, settings) : nullptr;
                if (target) {
                    try {
                        if (cmd == "playpause") target.TryTogglePlayPauseAsync().get();
                        else if (cmd == "next") target.TrySkipNextAsync().get();
                        else if (cmd == "prev") target.TrySkipPreviousAsync().get();
                    } catch (...) {
                    }
                }
            }

            MediaState next;
            next.sampledAtMs = UnixNowMs();

            for (const auto& s : sessions) {
                std::string id = to_string(s.SourceAppUserModelId());
                bool isPlaying = false;
                try {
                    auto pb = s.GetPlaybackInfo();
                    isPlaying = pb && pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                } catch (...) {
                }
                next.availableApps.push_back(AppInfo{
                    id,
                    SettingsStore::FriendlyAppName(id),
                    isPlaying,
                    settings.IsBlacklisted(id),
                });
            }

            auto active = manager ? PickSession(manager, sessions, settings) : nullptr;
            if (active) {
                next.app = to_string(active.SourceAppUserModelId());
                next.appName = SettingsStore::FriendlyAppName(next.app);

                auto playback = active.GetPlaybackInfo();
                bool isPlaying = false;
                if (playback) {
                    auto st = playback.PlaybackStatus();
                    if (st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                        next.status = "Playing";
                        isPlaying = true;
                    } else if (st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused) {
                        next.status = "Paused";
                    } else {
                        next.status = "Stopped";
                    }
                }

                auto props = active.TryGetMediaPropertiesAsync().get();
                if (props) {
                    next.title = to_string(props.Title());
                    next.artist = to_string(props.Artist());
                    next.album = to_string(props.AlbumTitle());
                    next.trackKey = next.app + "|" + next.artist + "|" + next.title;

                    // Re-read thumbnail on track change, and retry briefly if SMTC returned an empty
                    // or stale (previous track's) thumbnail (common with Spotify on track switch).
                    bool trackSwitched = false;
                    bool needArt = false;
                    uint64_t currentArtVersion = 0;
                    bool currentHasArt = false;
                    std::string currentAccent = "#ff4757";
                    {
                        std::lock_guard<std::mutex> lock(stateMutex_);
                        if (cachedArtTrackKey_ != next.trackKey) {
                            trackSwitched = true;
                            needArt = true;
                        } else if (artRetryCount_ > 0 && (art_.bytes.empty() || lastArtHash_ == prevTrackArtHash_)) {
                            needArt = true;
                        }
                        currentArtVersion = art_.version;
                        currentHasArt = !art_.bytes.empty();
                        currentAccent = state_.accentColor;
                    }

                    if (needArt && !next.title.empty()) {
                        std::vector<uint8_t> bytes;
                        try {
                            auto thumb = props.Thumbnail();
                            if (thumb) bytes = ReadThumbnailBytes(thumb);
                        } catch (...) {
                        }

                        uint64_t hash = bytes.empty() ? 0 : JsSafeHash(bytes);
                        std::string mime = bytes.empty() ? "image/jpeg" : DetectImageMime(bytes);
                        std::string accent = bytes.empty() ? "#ff4757" : ExtractAccentColor(bytes, "#ff4757");

                        std::lock_guard<std::mutex> lock(stateMutex_);
                        if (trackSwitched) {
                            prevTrackArtHash_ = lastArtHash_;
                            cachedArtTrackKey_ = next.trackKey;
                            artRetryCount_ = 8; // ~3.2s window at 400ms polling
                        } else if (artRetryCount_ > 0) {
                            artRetryCount_--;
                        }

                        if (bytes.empty()) {
                            art_.bytes.clear();
                            art_.mime = "image/jpeg";
                            art_.version = 0;
                            lastArtHash_ = 0;
                            next.hasArt = false;
                            next.artVersion = 0;
                            next.accentColor = accent;
                        } else {
                            if (hash != lastArtHash_) {
                                art_.bytes = std::move(bytes);
                                art_.mime = std::move(mime);
                                art_.version = hash;
                                lastArtHash_ = hash;
                            }
                            if (hash != prevTrackArtHash_) {
                                artRetryCount_ = 0; // Fresh cover arrived
                            }
                            next.hasArt = true;
                            next.artVersion = art_.version;
                            next.accentColor = accent;
                        }
                    } else {
                        next.hasArt = currentHasArt;
                        next.artVersion = currentArtVersion;
                        next.accentColor = currentAccent;
                    }
                }

                try {
                    auto timeline = active.GetTimelineProperties();
                    if (timeline) {
                        int64_t dur = 0;
                        next.positionMs = ComputeEstimatedPositionMs(timeline, isPlaying, dur);
                        next.durationMs = dur;
                    }
                } catch (...) {
                }
            } else {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (!cachedArtTrackKey_.empty() || !art_.bytes.empty()) {
                    cachedArtTrackKey_.clear();
                    art_.bytes.clear();
                    art_.mime = "image/jpeg";
                    art_.version = 0;
                    lastArtHash_ = 0;
                    prevTrackArtHash_ = 0;
                    artRetryCount_ = 0;
                }
                next.artVersion = art_.version;
                next.hasArt = false;
                next.accentColor = "#ff4757";
            }

            StateListener cb;
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                changed = !state_.VisuallyEquals(next);
                state_ = next;
                if (changed) cb = listener_;
            }
            if (cb) cb(next);

        } catch (...) {
            // Reset session manager on COM/WinRT disconnection so next loop reconnects cleanly
            manager = nullptr;
        }

        // Wait 400ms or wake early on command / refresh / stop
        std::unique_lock<std::mutex> lock(wakeMutex_);
        refreshRequested_ = false;
        wakeCv_.wait_for(lock, std::chrono::milliseconds(400), [this]() {
            return stop_.load() || refreshRequested_.load() || !pendingCommands_.empty();
        });
    }

    uninit_apartment();
}

} // namespace obs_music_dock
