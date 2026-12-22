#include "dock_widget.h"

#include <obs-frontend-api.h>
#include <obs.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaObject>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace obs_music_dock {

namespace {

constexpr const char* kOverlaySourceName = "Music Dock Overlay";

int64_t NowUnixMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

QString FormatTimeMs(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t totalSec = ms / 1000;
    int64_t mins = totalSec / 60;
    int64_t secs = totalSec % 60;
    return QString("%1:%2").arg(mins).arg(secs, 2, 10, QChar('0'));
}

QString ToQString(const std::string& utf8) {
    return QString::fromUtf8(utf8.c_str(), static_cast<int>(utf8.size()));
}

QFrame* CreateCard(QWidget* parent) {
    auto* frame = new QFrame(parent);
    frame->setObjectName("card");
    return frame;
}

QLabel* CreateSectionTitle(const QString& text, QWidget* parent) {
    auto* lbl = new QLabel(text, parent);
    lbl->setObjectName("sectionTitle");
    return lbl;
}

QSlider* CreateSlider(int min, int max, int value, QWidget* parent) {
    auto* slider = new QSlider(Qt::Horizontal, parent);
    slider->setRange(min, max);
    slider->setValue(value);
    return slider;
}

QString BuildAppsSignature(const std::vector<AppInfo>& apps, const Settings& settings) {
    QString sig = ToQString(settings.source);
    sig += "|BL:";
    for (const auto& b : settings.blacklist) {
        sig += ToQString(b) + ";";
    }
    sig += "|APPS:";
    for (const auto& a : apps) {
        sig += ToQString(a.id) + ":" + (a.playing ? "1" : "0") + ";";
    }
    return sig;
}

} // namespace

DockWidget::DockWidget(
    SettingsStore& settingsStore,
    MediaController& mediaController,
    HttpServer& httpServer,
    QWidget* parent
)
    : QWidget(parent),
      settingsStore_(settingsStore),
      mediaController_(mediaController),
      httpServer_(httpServer) {
    overlayUrl_ = "http://127.0.0.1:" + std::to_string(httpServer_.Port()) + "/overlay.html";

    BuildUi();
    ApplyThemeStyle();
    RefreshFromSettings();
    RefreshMediaPreview();
    UpdateServerStatus();

    progressTimer_ = new QTimer(this);
    progressTimer_->setInterval(250);
    connect(progressTimer_, &QTimer::timeout, this, &DockWidget::UpdateProgressTick);
    progressTimer_->start();
}

bool DockWidget::event(QEvent* e) {
    if (e && static_cast<int>(e->type()) == static_cast<int>(QEvent::User) + static_cast<int>(QEvent::Close)) {
        // Do NOT call hide() on the child widget itself: OBSDock manages dock visibility
        // and won't call show() on the inner widget when reopened from the Docks menu.
        if (progressTimer_) progressTimer_->stop();
        e->accept();
        return true;
    }
    return QWidget::event(e);
}

void DockWidget::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (progressTimer_ && !progressTimer_->isActive()) {
        progressTimer_->start();
    }
    RefreshMediaPreview();
    UpdateServerStatus();
}

void DockWidget::ApplyThemeStyle() {
    setStyleSheet(R"(
        QWidget#dockRoot {
            background: transparent;
            color: #eef1f6;
            font-size: 12px;
        }
        QFrame#card {
            background: rgba(255, 255, 255, 0.045);
            border: 1px solid rgba(255, 255, 255, 0.08);
            border-radius: 10px;
        }
        QLabel#sectionTitle {
            color: rgba(238, 241, 246, 0.58);
            font-size: 10px;
            font-weight: 700;
            letter-spacing: 0.8px;
            padding-left: 2px;
            margin-top: 4px;
        }
        QLabel#trackTitle {
            font-size: 13px;
            font-weight: 700;
            color: #ffffff;
        }
        QLabel#trackArtist {
            font-size: 11px;
            color: rgba(255, 255, 255, 0.7);
        }
        QLabel#badgePlaying {
            font-size: 9px;
            font-weight: 700;
            color: #3fb950;
            border: 1px solid rgba(63, 185, 80, 0.6);
            border-radius: 8px;
            padding: 1px 6px;
        }
        QLabel#badgePaused {
            font-size: 9px;
            font-weight: 700;
            color: #f78166;
            border: 1px solid rgba(247, 129, 102, 0.55);
            border-radius: 8px;
            padding: 1px 6px;
        }
        QLabel#artBox {
            background: #14171d;
            border: 1px solid rgba(255, 255, 255, 0.08);
            border-radius: 10px;
            font-size: 22px;
        }
        QLabel#valueLabel {
            color: rgba(255, 255, 255, 0.75);
            font-size: 11px;
            min-width: 38px;
        }
        QLabel#serverOk {
            color: #3fb950;
            font-size: 10px;
            font-weight: 600;
        }
        QLabel#serverErr {
            color: #f85149;
            font-size: 10px;
            font-weight: 600;
        }
        QLabel#feedbackLabel {
            color: #79c0ff;
            font-size: 10px;
        }
        QPushButton {
            background: rgba(255, 255, 255, 0.08);
            border: 1px solid rgba(255, 255, 255, 0.12);
            border-radius: 7px;
            padding: 6px 10px;
            color: #f0f3f8;
            font-weight: 600;
        }
        QPushButton:hover {
            background: rgba(255, 255, 255, 0.15);
        }
        QPushButton:pressed {
            background: rgba(255, 255, 255, 0.22);
        }
        QPushButton#primaryBtn {
            background: #2f81f7;
            border: 1px solid #58a6ff;
            color: #ffffff;
            padding: 8px 12px;
        }
        QPushButton#primaryBtn:hover {
            background: #388bfd;
        }
        QPushButton#ctrlBtn {
            min-width: 30px;
            max-width: 30px;
            min-height: 30px;
            max-height: 30px;
            padding: 0;
            border-radius: 15px;
            font-size: 12px;
        }
        QPushButton#playBtn {
            min-width: 36px;
            max-width: 36px;
            min-height: 36px;
            max-height: 36px;
            padding: 0;
            border-radius: 18px;
            background: #ffffff;
            color: #111318;
            font-size: 13px;
        }
        QPushButton#playBtn:hover {
            background: #e4e8ef;
        }
        QComboBox {
            background: rgba(0, 0, 0, 0.28);
            border: 1px solid rgba(255, 255, 255, 0.14);
            border-radius: 6px;
            padding: 4px 8px;
            color: #ffffff;
        }
        QProgressBar {
            background: rgba(255, 255, 255, 0.12);
            border: none;
            border-radius: 2px;
            max-height: 4px;
            min-height: 4px;
        }
        QProgressBar::chunk {
            background: #ff4757;
            border-radius: 2px;
        }
        QScrollArea {
            border: none;
            background: transparent;
        }
    )");
}

void DockWidget::BuildUi() {
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* root = new QWidget(scroll);
    root->setObjectName("dockRoot");
    auto* layout = new QVBoxLayout(root);
    layout->setContentsMargins(10, 10, 10, 12);
    layout->setSpacing(8);

    // Header
    auto* headerRow = new QHBoxLayout();
    auto* brandLabel = new QLabel("MUSIC DOCK", root);
    brandLabel->setStyleSheet("font-size: 13px; font-weight: 800; letter-spacing: 0.9px;");
    serverStatusLabel_ = new QLabel(root);
    headerRow->addWidget(brandLabel);
    headerRow->addStretch();
    headerRow->addWidget(serverStatusLabel_);
    layout->addLayout(headerRow);

    // Preview card
    auto* previewCard = CreateCard(root);
    auto* previewOuter = new QVBoxLayout(previewCard);
    previewOuter->setContentsMargins(10, 10, 10, 10);
    previewOuter->setSpacing(8);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(10);

    artLabel_ = new QLabel("♪", previewCard);
    artLabel_->setObjectName("artBox");
    artLabel_->setFixedSize(60, 60);
    artLabel_->setAlignment(Qt::AlignCenter);

    auto* infoCol = new QVBoxLayout();
    infoCol->setSpacing(2);
    titleLabel_ = new QLabel("Нет активного трека", previewCard);
    titleLabel_->setObjectName("trackTitle");
    artistLabel_ = new QLabel("—", previewCard);
    artistLabel_->setObjectName("trackArtist");

    auto* badgeRow = new QHBoxLayout();
    statusBadge_ = new QLabel("PAUSED", previewCard);
    statusBadge_->setObjectName("badgePaused");
    timeLabel_ = new QLabel("", previewCard);
    timeLabel_->setStyleSheet("color: rgba(255,255,255,0.55); font-size: 10px;");
    badgeRow->addWidget(statusBadge_);
    badgeRow->addSpacing(6);
    badgeRow->addWidget(timeLabel_);
    badgeRow->addStretch();

    infoCol->addWidget(titleLabel_);
    infoCol->addWidget(artistLabel_);
    infoCol->addLayout(badgeRow);

    topRow->addWidget(artLabel_);
    topRow->addLayout(infoCol, 1);
    previewOuter->addLayout(topRow);

    progressBar_ = new QProgressBar(previewCard);
    progressBar_->setTextVisible(false);
    progressBar_->setRange(0, 1000);
    progressBar_->setValue(0);
    previewOuter->addWidget(progressBar_);

    auto* ctrlRow = new QHBoxLayout();
    ctrlRow->setSpacing(8);
    ctrlRow->addStretch();
    auto* prevBtn = new QPushButton("⏮", previewCard);
    prevBtn->setObjectName("ctrlBtn");
    playPauseBtn_ = new QPushButton("▶", previewCard);
    playPauseBtn_->setObjectName("playBtn");
    auto* nextBtn = new QPushButton("⏭", previewCard);
    nextBtn->setObjectName("ctrlBtn");
    ctrlRow->addWidget(prevBtn);
    ctrlRow->addWidget(playPauseBtn_);
    ctrlRow->addWidget(nextBtn);
    ctrlRow->addStretch();
    previewOuter->addLayout(ctrlRow);

    connect(prevBtn, &QPushButton::clicked, this, [this]() { mediaController_.SendCommand("prev"); });
    connect(playPauseBtn_, &QPushButton::clicked, this, [this]() { mediaController_.SendCommand("playpause"); });
    connect(nextBtn, &QPushButton::clicked, this, [this]() { mediaController_.SendCommand("next"); });

    layout->addWidget(previewCard);

    // Quick OBS actions
    auto* addOverlayBtn = new QPushButton("+ Добавить оверлей в сцену", root);
    addOverlayBtn->setObjectName("primaryBtn");
    connect(addOverlayBtn, &QPushButton::clicked, this, &DockWidget::AddOrUpdateOverlaySource);
    layout->addWidget(addOverlayBtn);

    auto* quickRow = new QHBoxLayout();
    quickRow->setSpacing(6);
    auto* testBtn = new QPushButton("Показать (тест)", root);
    auto* copyBtn = new QPushButton("Копировать URL", root);
    connect(testBtn, &QPushButton::clicked, this, [this]() {
        httpServer_.BroadcastTest();
        if (actionFeedbackLabel_) actionFeedbackLabel_->setText("Отправлен тестовый показ оверлея");
    });
    connect(copyBtn, &QPushButton::clicked, this, &DockWidget::CopyOverlayUrl);
    quickRow->addWidget(testBtn);
    quickRow->addWidget(copyBtn);
    layout->addLayout(quickRow);

    actionFeedbackLabel_ = new QLabel("", root);
    actionFeedbackLabel_->setObjectName("feedbackLabel");
    actionFeedbackLabel_->setAlignment(Qt::AlignCenter);
    layout->addWidget(actionFeedbackLabel_);

    // Source & Blacklist
    layout->addWidget(CreateSectionTitle("ИСТОЧНИК И ФИЛЬТР", root));
    auto* sourceCard = CreateCard(root);
    auto* sourceLayout = new QVBoxLayout(sourceCard);
    sourceLayout->setContentsMargins(10, 10, 10, 10);
    sourceLayout->setSpacing(6);

    sourceCombo_ = new QComboBox(sourceCard);
    sourceCombo_->addItem("Авто (приоритет активному)", "auto");
    connect(sourceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        std::string selected = sourceCombo_->itemData(idx).toString().toStdString();
        PushSettingsPatch({{"source", selected}});
    });
    sourceLayout->addWidget(sourceCombo_);

    auto* blTitle = new QLabel("Скрыть из Auto (чёрный список):", sourceCard);
    blTitle->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 10px;");
    sourceLayout->addWidget(blTitle);

    blacklistLayout_ = new QVBoxLayout();
    blacklistLayout_->setSpacing(4);
    blacklistEmptyLabel_ = new QLabel("Активные плееры не обнаружены", sourceCard);
    blacklistEmptyLabel_->setStyleSheet("color: rgba(255,255,255,0.42); font-size: 10px;");
    blacklistLayout_->addWidget(blacklistEmptyLabel_);
    sourceLayout->addLayout(blacklistLayout_);

    layout->addWidget(sourceCard);

    // Appearance
    layout->addWidget(CreateSectionTitle("ВНЕШНИЙ ВИД", root));
    auto* styleCard = CreateCard(root);
    auto* styleGrid = new QGridLayout(styleCard);
    styleGrid->setContentsMargins(10, 10, 10, 10);
    styleGrid->setVerticalSpacing(8);
    styleGrid->setHorizontalSpacing(8);

    int row = 0;
    auto addComboRow = [&](const QString& label, QComboBox*& combo) {
        styleGrid->addWidget(new QLabel(label, styleCard), row, 0);
        combo = new QComboBox(styleCard);
        styleGrid->addWidget(combo, row, 1, 1, 2);
        row++;
    };
    auto addSliderRow = [&](const QString& label, int min, int max, int val, QSlider*& slider, QLabel*& valLbl) {
        styleGrid->addWidget(new QLabel(label, styleCard), row, 0);
        slider = CreateSlider(min, max, val, styleCard);
        valLbl = new QLabel(styleCard);
        valLbl->setObjectName("valueLabel");
        valLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        styleGrid->addWidget(slider, row, 1);
        styleGrid->addWidget(valLbl, row, 2);
        row++;
    };

    addComboRow("Тема", themeCombo_);
    themeCombo_->addItem("Стекло (Aura)", "aura");
    themeCombo_->addItem("Винил", "vinyl");
    themeCombo_->addItem("Минимализм", "minimal");
    themeCombo_->addItem("Капсула (Pill)", "pill");

    addComboRow("Угол экрана", cornerCombo_);
    cornerCombo_->addItem("Слева снизу", "bl");
    cornerCombo_->addItem("Справа снизу", "br");
    cornerCombo_->addItem("Слева сверху", "tl");
    cornerCombo_->addItem("Справа сверху", "tr");

    addSliderRow("Отступ X", 0, 300, 24, marginXSlider_, marginXVal_);
    addSliderRow("Отступ Y", 0, 300, 24, marginYSlider_, marginYVal_);
    addSliderRow("Масштаб", 50, 200, 100, scaleSlider_, scaleVal_);
    addSliderRow("Ширина", 220, 800, 400, widthSlider_, widthVal_);
    addSliderRow("Скругление", 0, 50, 20, radiusSlider_, radiusVal_);
    addSliderRow("Прозрачность", 0, 100, 80, opacitySlider_, opacityVal_);
    addSliderRow("Яркость", 20, 150, 100, brightnessSlider_, brightnessVal_);

    // Colors
    styleGrid->addWidget(new QLabel("Цвет фона", styleCard), row, 0);
    bgColorBtn_ = new QPushButton("#161b22", styleCard);
    styleGrid->addWidget(bgColorBtn_, row, 1, 1, 2);
    row++;

    styleGrid->addWidget(new QLabel("Акцент вручную", styleCard), row, 0);
    accentColorBtn_ = new QPushButton("#ff4757", styleCard);
    styleGrid->addWidget(accentColorBtn_, row, 1, 1, 2);
    row++;

    autoAccentCheck_ = new QCheckBox("Авто-акцент из обложки", styleCard);
    ambilightCheck_ = new QCheckBox("Свечение Ambilight", styleCard);
    equalizerCheck_ = new QCheckBox("Анимированный эквалайзер", styleCard);
    progressCheck_ = new QCheckBox("Прогресс-бар и таймер", styleCard);

    styleGrid->addWidget(autoAccentCheck_, row++, 0, 1, 3);
    styleGrid->addWidget(ambilightCheck_, row++, 0, 1, 3);
    styleGrid->addWidget(equalizerCheck_, row++, 0, 1, 3);
    styleGrid->addWidget(progressCheck_, row++, 0, 1, 3);

    layout->addWidget(styleCard);

    // Visibility & animation
    layout->addWidget(CreateSectionTitle("ПОКАЗ И АНИМАЦИЯ", root));
    auto* visCard = CreateCard(root);
    auto* visGrid = new QGridLayout(visCard);
    visGrid->setContentsMargins(10, 10, 10, 10);
    visGrid->setVerticalSpacing(8);
    visGrid->setHorizontalSpacing(8);

    autoShowCheck_ = new QCheckBox("Авто-скрытие после смены трека", visCard);
    trackAnimCheck_ = new QCheckBox("Плавная анимация смены трека", visCard);
    visGrid->addWidget(autoShowCheck_, 0, 0, 1, 2);

    visGrid->addWidget(new QLabel("Время показа", visCard), 1, 0);
    durationCombo_ = new QComboBox(visCard);
    durationCombo_->addItem("3 секунды", 3);
    durationCombo_->addItem("5 секунд", 5);
    durationCombo_->addItem("10 секунд", 10);
    durationCombo_->addItem("Всегда", 0);
    visGrid->addWidget(durationCombo_, 1, 1);

    visGrid->addWidget(new QLabel("Анимация", visCard), 2, 0);
    animDirCombo_ = new QComboBox(visCard);
    animDirCombo_->addItem("Авто (от края)", "auto");
    animDirCombo_->addItem("Слева", "left");
    animDirCombo_->addItem("Справа", "right");
    animDirCombo_->addItem("Снизу", "bottom");
    animDirCombo_->addItem("Сверху", "top");
    visGrid->addWidget(animDirCombo_, 2, 1);

    visGrid->addWidget(trackAnimCheck_, 3, 0, 1, 2);

    layout->addWidget(visCard);
    layout->addStretch();

    scroll->setWidget(root);
    outerLayout->addWidget(scroll);

    // Wire style controls
    connect(themeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        std::string theme = themeCombo_->itemData(idx).toString().toStdString();
        json patch = {{"theme", theme}};
        if (theme == "aura") {
            patch["bgColor"] = "#161b22";
            patch["opacity"] = 80;
            patch["borderRadius"] = 20;
            patch["width"] = 400;
        } else if (theme == "vinyl") {
            patch["bgColor"] = "#141416";
            patch["opacity"] = 78;
            patch["borderRadius"] = 50;
            patch["width"] = 420;
        } else if (theme == "minimal") {
            patch["bgColor"] = "#101216";
            patch["opacity"] = 60;
            patch["borderRadius"] = 6;
            patch["width"] = 380;
        } else if (theme == "pill") {
            patch["bgColor"] = "#0d0f14";
            patch["opacity"] = 88;
            patch["borderRadius"] = 40;
            patch["width"] = 340;
        }
        PushSettingsPatch(patch);
    });

    connect(cornerCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        PushSettingsPatch({{"corner", cornerCombo_->itemData(idx).toString().toStdString()}});
    });

    connect(marginXSlider_, &QSlider::valueChanged, this, [this](int v) {
        marginXVal_->setText(QString("%1px").arg(v));
        if (!updatingUi_) PushSettingsPatch({{"marginX", v}});
    });
    connect(marginYSlider_, &QSlider::valueChanged, this, [this](int v) {
        marginYVal_->setText(QString("%1px").arg(v));
        if (!updatingUi_) PushSettingsPatch({{"marginY", v}});
    });
    connect(scaleSlider_, &QSlider::valueChanged, this, [this](int v) {
        double s = v / 100.0;
        scaleVal_->setText(QString::number(s, 'f', 2) + "x");
        if (!updatingUi_) PushSettingsPatch({{"scale", s}});
    });
    connect(widthSlider_, &QSlider::valueChanged, this, [this](int v) {
        widthVal_->setText(QString("%1px").arg(v));
        if (!updatingUi_) PushSettingsPatch({{"width", v}});
    });
    connect(radiusSlider_, &QSlider::valueChanged, this, [this](int v) {
        radiusVal_->setText(QString("%1px").arg(v));
        if (!updatingUi_) PushSettingsPatch({{"borderRadius", v}});
    });
    connect(opacitySlider_, &QSlider::valueChanged, this, [this](int v) {
        opacityVal_->setText(QString("%1%").arg(v));
        if (!updatingUi_) PushSettingsPatch({{"opacity", v}});
    });
    connect(brightnessSlider_, &QSlider::valueChanged, this, [this](int v) {
        brightnessVal_->setText(QString("%1%").arg(v));
        if (!updatingUi_) PushSettingsPatch({{"brightness", v}});
    });

    connect(bgColorBtn_, &QPushButton::clicked, this, [this]() {
        Settings cur = settingsStore_.Get();
        QColor chosen = QColorDialog::getColor(QColor(ToQString(cur.bgColor)), this, "Цвет фона оверлея");
        if (chosen.isValid()) {
            PushSettingsPatch({{"bgColor", chosen.name().toStdString()}});
        }
    });
    connect(accentColorBtn_, &QPushButton::clicked, this, [this]() {
        Settings cur = settingsStore_.Get();
        QColor chosen = QColorDialog::getColor(QColor(ToQString(cur.accentColor)), this, "Акцентный цвет");
        if (chosen.isValid()) {
            PushSettingsPatch({{"accentColor", chosen.name().toStdString()}, {"autoAccent", false}});
        }
    });

    connect(autoAccentCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (!updatingUi_) PushSettingsPatch({{"autoAccent", v}});
    });
    connect(ambilightCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (!updatingUi_) PushSettingsPatch({{"ambilight", v}});
    });
    connect(equalizerCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (!updatingUi_) PushSettingsPatch({{"showEqualizer", v}});
    });
    connect(progressCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (!updatingUi_) PushSettingsPatch({{"showProgress", v}});
    });
    connect(autoShowCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (!updatingUi_) PushSettingsPatch({{"autoShow", v}});
    });
    connect(trackAnimCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (!updatingUi_) PushSettingsPatch({{"trackChangeAnim", v}});
    });
    connect(durationCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        PushSettingsPatch({{"showDuration", durationCombo_->itemData(idx).toInt()}});
    });
    connect(animDirCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        PushSettingsPatch({{"animationDir", animDirCombo_->itemData(idx).toString().toStdString()}});
    });
}

void DockWidget::UpdateColorButtonStyle(QPushButton* btn, const std::string& hexColor) {
    QColor c(ToQString(hexColor));
    QString fg = (c.lightness() > 140) ? "#111318" : "#ffffff";
    btn->setText(ToQString(hexColor));
    btn->setStyleSheet(QString("background: %1; color: %2; border: 1px solid rgba(255,255,255,0.22); border-radius: 6px; padding: 4px 8px; font-weight: 600;")
                           .arg(ToQString(hexColor), fg));
}

void DockWidget::PushSettingsPatch(const json& patch) {
    settingsStore_.Update(patch, true);
    mediaController_.RequestRefresh();
    RefreshFromSettings();
}

void DockWidget::RefreshFromSettings() {
    Settings s = settingsStore_.Get();
    updatingUi_ = true;

    auto setComboByData = [](QComboBox* combo, const QVariant& val) {
        int idx = combo->findData(val);
        if (idx >= 0) combo->setCurrentIndex(idx);
    };

    setComboByData(themeCombo_, ToQString(s.theme));
    setComboByData(cornerCombo_, ToQString(s.corner));
    setComboByData(durationCombo_, s.showDuration);
    setComboByData(animDirCombo_, ToQString(s.animationDir));

    marginXSlider_->setValue(s.marginX);
    marginXVal_->setText(QString("%1px").arg(s.marginX));
    marginYSlider_->setValue(s.marginY);
    marginYVal_->setText(QString("%1px").arg(s.marginY));

    int scaleInt = static_cast<int>(std::round(s.scale * 100.0));
    scaleSlider_->setValue(scaleInt);
    scaleVal_->setText(QString::number(s.scale, 'f', 2) + "x");

    widthSlider_->setValue(s.width);
    widthVal_->setText(QString("%1px").arg(s.width));
    radiusSlider_->setValue(s.borderRadius);
    radiusVal_->setText(QString("%1px").arg(s.borderRadius));
    opacitySlider_->setValue(s.opacity);
    opacityVal_->setText(QString("%1%").arg(s.opacity));
    brightnessSlider_->setValue(s.brightness);
    brightnessVal_->setText(QString("%1%").arg(s.brightness));

    UpdateColorButtonStyle(bgColorBtn_, s.bgColor);
    UpdateColorButtonStyle(accentColorBtn_, s.accentColor);
    accentColorBtn_->setEnabled(!s.autoAccent);

    autoAccentCheck_->setChecked(s.autoAccent);
    ambilightCheck_->setChecked(s.ambilight);
    equalizerCheck_->setChecked(s.showEqualizer);
    progressCheck_->setChecked(s.showProgress);
    autoShowCheck_->setChecked(s.autoShow);
    trackAnimCheck_->setChecked(s.trackChangeAnim);

    updatingUi_ = false;

    RebuildBlacklistUi(lastState_.availableApps, s);
}

void DockWidget::RebuildBlacklistUi(const std::vector<AppInfo>& apps, const Settings& settings) {
    QString sig = BuildAppsSignature(apps, settings);
    if (sig == lastAppsSignature_) return;
    lastAppsSignature_ = sig;

    updatingUi_ = true;

    // Update source dropdown
    sourceCombo_->clear();
    sourceCombo_->addItem("Авто (приоритет активному)", "auto");
    for (const auto& a : apps) {
        QString label = ToQString(a.name);
        if (a.playing) label += "  ●";
        if (a.blacklisted) label += " (скрыт)";
        sourceCombo_->addItem(label, ToQString(a.id));
    }
    int curIdx = sourceCombo_->findData(ToQString(settings.source));
    sourceCombo_->setCurrentIndex(curIdx >= 0 ? curIdx : 0);

    // Clear old blacklist checkboxes
    while (QLayoutItem* item = blacklistLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }

    // Merge active apps with any previously blacklisted entries so user can always uncheck them
    std::vector<std::pair<std::string, std::string>> entries;
    for (const auto& a : apps) {
        entries.emplace_back(a.id, a.name + (a.playing ? " ●" : ""));
    }
    for (const auto& bl : settings.blacklist) {
        bool exists = std::any_of(entries.begin(), entries.end(), [&](const auto& p) { return p.first == bl; });
        if (!exists) {
            entries.emplace_back(bl, SettingsStore::FriendlyAppName(bl));
        }
    }

    if (entries.empty()) {
        blacklistEmptyLabel_ = new QLabel("Активные плееры не обнаружены", this);
        blacklistEmptyLabel_->setStyleSheet("color: rgba(255,255,255,0.42); font-size: 10px;");
        blacklistLayout_->addWidget(blacklistEmptyLabel_);
    } else {
        blacklistEmptyLabel_ = nullptr;
        for (const auto& [id, name] : entries) {
            auto* cb = new QCheckBox(ToQString(name), this);
            cb->setToolTip(ToQString(id));
            cb->setChecked(settings.IsBlacklisted(id));
            std::string appId = id;
            connect(cb, &QCheckBox::toggled, this, [this, appId](bool checked) {
                if (updatingUi_) return;
                Settings cur = settingsStore_.Get();
                auto bl = cur.blacklist;
                bl.erase(std::remove(bl.begin(), bl.end(), appId), bl.end());
                if (checked) bl.push_back(appId);
                PushSettingsPatch({{"blacklist", bl}});
            });
            blacklistLayout_->addWidget(cb);
        }
    }

    updatingUi_ = false;
}

void DockWidget::RefreshMediaPreview() {
    lastState_ = mediaController_.GetState();
    Settings settings = settingsStore_.Get();

    if (lastState_.title.empty()) {
        titleLabel_->setText("Нет активного трека");
        artistLabel_->setText("—");
    } else {
        titleLabel_->setText(ToQString(lastState_.title));
        QString sub = ToQString(lastState_.artist);
        if (!lastState_.appName.empty()) {
            sub = sub.isEmpty() ? ToQString(lastState_.appName) : (sub + " · " + ToQString(lastState_.appName));
        }
        artistLabel_->setText(sub);
    }

    bool isPlaying = (lastState_.status == "Playing");
    statusBadge_->setText(isPlaying ? "PLAYING" : (lastState_.status == "Paused" ? "PAUSED" : "STOPPED"));
    statusBadge_->setObjectName(isPlaying ? "badgePlaying" : "badgePaused");
    statusBadge_->style()->unpolish(statusBadge_);
    statusBadge_->style()->polish(statusBadge_);
    playPauseBtn_->setText(isPlaying ? "⏸" : "▶");

    std::string effectiveAccent = settings.autoAccent ? lastState_.accentColor : settings.accentColor;
    progressBar_->setStyleSheet(QString("QProgressBar { background: rgba(255,255,255,0.12); border: none; border-radius: 2px; max-height: 4px; min-height: 4px; }"
                                        "QProgressBar::chunk { background: %1; border-radius: 2px; }")
                                    .arg(ToQString(effectiveAccent)));

    if (lastState_.artVersion != lastArtVersion_) {
        lastArtVersion_ = lastState_.artVersion;
        if (lastState_.hasArt) {
            ArtData art = mediaController_.GetArt();
            QPixmap pix;
            if (!art.bytes.empty() && pix.loadFromData(art.bytes.data(), static_cast<uint>(art.bytes.size()))) {
                artLabel_->setPixmap(pix.scaled(artLabel_->size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
                artLabel_->setText("");
            } else {
                artLabel_->setPixmap(QPixmap());
                artLabel_->setText("♪");
            }
        } else {
            artLabel_->setPixmap(QPixmap());
            artLabel_->setText("♪");
        }
    }

    RebuildBlacklistUi(lastState_.availableApps, settings);
    UpdateProgressTick();
}

void DockWidget::UpdateProgressTick() {
    if (lastState_.durationMs <= 0) {
        progressBar_->setValue(0);
        timeLabel_->setText("");
        return;
    }
    int64_t pos = lastState_.positionMs;
    if (lastState_.status == "Playing" && lastState_.sampledAtMs > 0) {
        int64_t elapsed = std::max<int64_t>(0, NowUnixMs() - lastState_.sampledAtMs);
        pos += elapsed;
    }
    pos = std::clamp<int64_t>(pos, 0, lastState_.durationMs);
    int permille = static_cast<int>((pos * 1000) / lastState_.durationMs);
    progressBar_->setValue(permille);
    timeLabel_->setText(FormatTimeMs(pos) + " / " + FormatTimeMs(lastState_.durationMs));
}

void DockWidget::UpdateServerStatus() {
    overlayUrl_ = "http://127.0.0.1:" + std::to_string(httpServer_.Port()) + "/overlay.html";
    if (httpServer_.IsRunning()) {
        serverStatusLabel_->setObjectName("serverOk");
        serverStatusLabel_->setText(QString("● :%1").arg(httpServer_.Port()));
    } else {
        serverStatusLabel_->setObjectName("serverErr");
        serverStatusLabel_->setText("● Ошибка порта");
        serverStatusLabel_->setToolTip(ToQString(httpServer_.LastError()));
    }
    serverStatusLabel_->style()->unpolish(serverStatusLabel_);
    serverStatusLabel_->style()->polish(serverStatusLabel_);
}

void DockWidget::CopyOverlayUrl() {
    overlayUrl_ = "http://127.0.0.1:" + std::to_string(httpServer_.Port()) + "/overlay.html";
    if (QClipboard* cb = QApplication::clipboard()) {
        cb->setText(ToQString(overlayUrl_));
        actionFeedbackLabel_->setText("Ссылка скопирована: " + ToQString(overlayUrl_));
    }
}

void DockWidget::AddOrUpdateOverlaySource() {
    overlayUrl_ = "http://127.0.0.1:" + std::to_string(httpServer_.Port()) + "/overlay.html";

    obs_data_t* sourceSettings = obs_data_create();
    obs_data_set_string(sourceSettings, "url", overlayUrl_.c_str());
    obs_data_set_int(sourceSettings, "width", 1920);
    obs_data_set_int(sourceSettings, "height", 1080);
    obs_data_set_bool(sourceSettings, "restart_when_active", false);
    obs_data_set_bool(sourceSettings, "shutdown", false);
    obs_data_set_bool(sourceSettings, "is_local_file", false);

    obs_source_t* existing = obs_get_source_by_name(kOverlaySourceName);
    if (existing) {
        obs_source_update(existing, sourceSettings);
        obs_source_t* sceneSource = obs_frontend_get_current_scene();
        if (sceneSource) {
            obs_scene_t* scene = obs_scene_from_source(sceneSource);
            if (scene) {
                obs_sceneitem_t* item = obs_scene_find_source(scene, kOverlaySourceName);
                if (!item) {
                    obs_scene_add(scene, existing);
                } else {
                    obs_sceneitem_set_visible(item, true);
                }
            }
            obs_source_release(sceneSource);
        }
        obs_source_release(existing);
        obs_data_release(sourceSettings);
        actionFeedbackLabel_->setText("Оверлей обновлён в текущей сцене");
        return;
    }

    obs_source_t* created = obs_source_create("browser_source", kOverlaySourceName, sourceSettings, nullptr);
    obs_data_release(sourceSettings);
    if (!created) {
        actionFeedbackLabel_->setText("Не удалось создать browser_source");
        return;
    }

    obs_source_t* sceneSource = obs_frontend_get_current_scene();
    if (sceneSource) {
        obs_scene_t* scene = obs_scene_from_source(sceneSource);
        if (scene) {
            obs_scene_add(scene, created);
            actionFeedbackLabel_->setText("Добавлено: «Music Dock Overlay»");
        }
        obs_source_release(sceneSource);
    } else {
        actionFeedbackLabel_->setText("Источник создан, но активная сцена не найдена");
    }
    obs_source_release(created);
}

void DockWidget::OnExternalStateChanged() {
    RefreshMediaPreview();
}

void DockWidget::OnExternalSettingsChanged() {
    RefreshFromSettings();
    RefreshMediaPreview();
}

} // namespace obs_music_dock
