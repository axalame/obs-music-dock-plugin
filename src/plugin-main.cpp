#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/bmem.h>

#include <QMetaObject>
#include <QPointer>

#include <filesystem>
#include <memory>
#include <string>

#include "dock_widget.h"
#include "http_server.h"
#include "media_controller.h"
#include "settings.h"
#include "twir_sync.h"

OBS_DECLARE_MODULE()
OBS_MODULE_AUTHOR("axalame")
OBS_MODULE_USE_DEFAULT_LOCALE("obs-music-dock", "en-US")

const char* obs_module_name(void) {
    return "OBS Music Dock";
}

const char* obs_module_description(void) {
    return "Native OBS Studio dock and SSE stream overlay for Windows SMTC media players";
}

namespace {

std::unique_ptr<obs_music_dock::SettingsStore> g_settings;
std::unique_ptr<obs_music_dock::MediaController> g_media;
std::unique_ptr<obs_music_dock::TwirSync> g_twir;
std::unique_ptr<obs_music_dock::HttpServer> g_server;
QPointer<obs_music_dock::DockWidget> g_dock;

std::string ResolveDataDir() {
    // Prefer locating a concrete asset so parent path works on both OBS 33 flat layout and legacy layouts
    if (char* overlayPath = obs_module_file("overlay.html")) {
        std::string full(overlayPath);
        bfree(overlayPath);
        size_t pos = full.find_last_of("/\\");
        if (pos != std::string::npos) {
            return full.substr(0, pos);
        }
        return full;
    }
    if (char* rootPath = obs_module_file("")) {
        std::string res(rootPath);
        bfree(rootPath);
        return res;
    }
    return {};
}

} // namespace

bool obs_module_load(void) {
    g_settings = std::make_unique<obs_music_dock::SettingsStore>();
    std::string configDir;
    if (char* cfgDir = obs_module_config_path("")) {
        configDir = cfgDir;
        g_settings->Load(configDir);
        bfree(cfgDir);
    }

    std::string dataDir = ResolveDataDir();
    int port = g_settings->Get().port;

    g_media = std::make_unique<obs_music_dock::MediaController>(*g_settings);
    g_twir = std::make_unique<obs_music_dock::TwirSync>(*g_settings);
    g_twir->LoadAuth(configDir);
    g_server = std::make_unique<obs_music_dock::HttpServer>(*g_settings, *g_media, *g_twir);

    g_settings->SetListener([](const obs_music_dock::Settings& updated) {
        if (g_server) g_server->BroadcastSettings(updated);
        if (g_twir && g_media) g_twir->NotifyMediaState(g_media->GetState());
        if (g_dock) {
            QMetaObject::invokeMethod(g_dock.data(), "OnExternalSettingsChanged", Qt::QueuedConnection);
        }
    });

    g_media->SetListener([](const obs_music_dock::MediaState& state) {
        if (g_server) g_server->BroadcastState(state);
        if (g_twir) g_twir->NotifyMediaState(state);
        if (g_dock) {
            QMetaObject::invokeMethod(g_dock.data(), "OnExternalStateChanged", Qt::QueuedConnection);
        }
    });

    g_twir->SetStatusListener([](const obs_music_dock::TwirStatus&) {
        if (g_dock) {
            QMetaObject::invokeMethod(g_dock.data(), "OnExternalTwirStatusChanged", Qt::QueuedConnection);
        }
    });

    g_server->Start(dataDir, port);
    g_media->Start();
    g_twir->Start();

    // Register native Qt6 Dock inside OBS
    g_dock = new obs_music_dock::DockWidget(*g_settings, *g_media, *g_server, *g_twir);
    if (!obs_frontend_add_dock_by_id("obs-music-dock", "Music Dock", g_dock.data())) {
        blog(LOG_WARNING, "[obs-music-dock] Failed to register dock widget");
        delete g_dock.data();
        g_dock = nullptr;
    }

    if (g_server->IsRunning()) {
        blog(
            LOG_INFO,
            "[obs-music-dock] Loaded v%s | server=http://127.0.0.1:%d | data=%s",
            PLUGIN_VERSION,
            g_server->Port(),
            dataDir.c_str()
        );
    } else {
        blog(
            LOG_WARNING,
            "[obs-music-dock] Loaded v%s | HTTP server FAILED: %s | data=%s",
            PLUGIN_VERSION,
            g_server->LastError().c_str(),
            dataDir.c_str()
        );
    }

    return true;
}

void obs_module_unload(void) {
    blog(LOG_INFO, "[obs-music-dock] Unloading...");

    if (g_settings) g_settings->SetListener(nullptr);
    if (g_media) g_media->SetListener(nullptr);
    if (g_twir) g_twir->SetStatusListener(nullptr);

    if (g_server) g_server->Stop();
    if (g_media) g_media->Stop();
    if (g_twir) g_twir->Stop();

    g_dock = nullptr;
    g_server.reset();
    g_twir.reset();
    g_media.reset();
    g_settings.reset();
}
