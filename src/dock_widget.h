#pragma once

#include <QWidget>
#include <QString>

#include <cstdint>
#include <string>
#include <vector>

#include "http_server.h"
#include "media_controller.h"
#include "settings.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QTimer;
class QVBoxLayout;

namespace obs_music_dock {

class DockWidget : public QWidget {
    Q_OBJECT

public:
    DockWidget(
        SettingsStore& settingsStore,
        MediaController& mediaController,
        HttpServer& httpServer,
        QWidget* parent = nullptr
    );
    ~DockWidget() override = default;

public slots:
    void OnExternalStateChanged();
    void OnExternalSettingsChanged();

protected:
    bool event(QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    void BuildUi();
    void ApplyThemeStyle();
    void RefreshFromSettings();
    void RefreshMediaPreview();
    void RebuildBlacklistUi(const std::vector<AppInfo>& apps, const Settings& settings);
    void UpdateProgressTick();
    void PushSettingsPatch(const json& patch);
    void AddOrUpdateOverlaySource();
    void CopyOverlayUrl();
    void UpdateServerStatus();
    void UpdateColorButtonStyle(QPushButton* btn, const std::string& hexColor);

    SettingsStore& settingsStore_;
    MediaController& mediaController_;
    HttpServer& httpServer_;

    bool updatingUi_ = false;
    uint64_t lastArtVersion_ = 0;
    QString lastAppsSignature_;
    std::string overlayUrl_;
    MediaState lastState_;

    // Header / Server
    QLabel* serverStatusLabel_ = nullptr;
    QLabel* actionFeedbackLabel_ = nullptr;

    // Preview card
    QLabel* artLabel_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QLabel* artistLabel_ = nullptr;
    QLabel* statusBadge_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QPushButton* playPauseBtn_ = nullptr;

    // Sources & Blacklist
    QComboBox* sourceCombo_ = nullptr;
    QVBoxLayout* blacklistLayout_ = nullptr;
    QLabel* blacklistEmptyLabel_ = nullptr;

    // Appearance controls
    QComboBox* themeCombo_ = nullptr;
    QComboBox* cornerCombo_ = nullptr;
    QSlider* marginXSlider_ = nullptr;
    QLabel* marginXVal_ = nullptr;
    QSlider* marginYSlider_ = nullptr;
    QLabel* marginYVal_ = nullptr;
    QSlider* scaleSlider_ = nullptr;
    QLabel* scaleVal_ = nullptr;
    QSlider* widthSlider_ = nullptr;
    QLabel* widthVal_ = nullptr;
    QSlider* radiusSlider_ = nullptr;
    QLabel* radiusVal_ = nullptr;
    QSlider* opacitySlider_ = nullptr;
    QLabel* opacityVal_ = nullptr;
    QSlider* brightnessSlider_ = nullptr;
    QLabel* brightnessVal_ = nullptr;

    QPushButton* bgColorBtn_ = nullptr;
    QPushButton* accentColorBtn_ = nullptr;
    QCheckBox* autoAccentCheck_ = nullptr;
    QCheckBox* ambilightCheck_ = nullptr;
    QCheckBox* equalizerCheck_ = nullptr;
    QCheckBox* progressCheck_ = nullptr;

    // Visibility controls
    QCheckBox* autoShowCheck_ = nullptr;
    QComboBox* durationCombo_ = nullptr;
    QComboBox* animDirCombo_ = nullptr;
    QCheckBox* trackAnimCheck_ = nullptr;

    QTimer* progressTimer_ = nullptr;
};

} // namespace obs_music_dock
