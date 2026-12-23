#pragma once

#include <QImage>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <string>
#include <vector>

#include "http_server.h"
#include "media_controller.h"
#include "settings.h"
#include "twir_sync.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QShowEvent;
class QSlider;
class QTimer;
class QVBoxLayout;

namespace obs_music_dock {

class AmbientBackdropWidget : public QWidget {
public:
    explicit AmbientBackdropWidget(QWidget* parent = nullptr);
    void SetBackdropImage(const QImage& source);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage blurred_;
};

class DockWidget : public QWidget {
    Q_OBJECT

public:
    DockWidget(
        SettingsStore& settingsStore,
        MediaController& mediaController,
        HttpServer& httpServer,
        TwirSync& twirSync,
        QWidget* parent = nullptr
    );
    ~DockWidget() override = default;

public slots:
    void OnExternalStateChanged();
    void OnExternalSettingsChanged();
    void OnExternalTwirStatusChanged();

protected:
    bool event(QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    void BuildUi();
    void ApplyThemeStyle(const std::string& accentHex);
    void RefreshFromSettings();
    void RefreshMediaPreview();
    void RebuildBlacklistUi(const std::vector<AppInfo>& apps, const Settings& settings);
    void UpdateProgressTick();
    void PushSettingsPatch(const json& patch);
    void AddOrUpdateOverlaySource();
    void CopyOverlayUrl();
    void UpdateServerStatus();
    void UpdateTwirStatus();
    void UpdateColorSwatchButton(QPushButton* btn, const std::string& hexColor);

    SettingsStore& settingsStore_;
    MediaController& mediaController_;
    HttpServer& httpServer_;
    TwirSync& twirSync_;

    bool updatingUi_ = false;
    uint64_t lastArtVersion_ = 0;
    std::string lastAccentApplied_;
    QString lastAppsSignature_;
    std::string overlayUrl_;
    MediaState lastState_;

    AmbientBackdropWidget* backdrop_ = nullptr;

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

    // Twir integration controls
    QLabel* twirStatusLabel_ = nullptr;
    QLabel* twirSyncedLabel_ = nullptr;
    QCheckBox* twirEnabledCheck_ = nullptr;
    QLineEdit* twirFormatEdit_ = nullptr;
    QLineEdit* twirPausedEdit_ = nullptr;
    QPushButton* twirConnectBtn_ = nullptr;
    QPushButton* twirSyncBtn_ = nullptr;

    QTimer* progressTimer_ = nullptr;
};

} // namespace obs_music_dock
