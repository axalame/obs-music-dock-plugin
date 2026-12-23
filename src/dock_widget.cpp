#include "dock_widget.h"

#include <obs-frontend-api.h>
#include <obs.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLinearGradient>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QPolygonF>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariant>

#include <algorithm>
#include <chrono>
#include <cmath>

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

QPixmap MakeRoundedCover(const QPixmap& src, int size, int radius) {
    QPixmap out(size, size);
    out.fill(Qt::transparent);

    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QPainterPath path;
    path.addRoundedRect(0, 0, size, size, radius, radius);
    painter.setClipPath(path);

    QPixmap scaled = src.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    int x = (size - scaled.width()) / 2;
    int y = (size - scaled.height()) / 2;
    painter.drawPixmap(x, y, scaled);
    return out;
}

QIcon MakeMediaIcon(const QString& kind, const QColor& color, int size = 20) {
    QPixmap px(size, size);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(color);

    const qreal s = size;
    if (kind == "play") {
        QPolygonF tri;
        tri << QPointF(s * 0.30, s * 0.18)
            << QPointF(s * 0.80, s * 0.50)
            << QPointF(s * 0.30, s * 0.82);
        p.drawPolygon(tri);
    } else if (kind == "pause") {
        p.drawRoundedRect(QRectF(s * 0.24, s * 0.20, s * 0.19, s * 0.60), 1.5, 1.5);
        p.drawRoundedRect(QRectF(s * 0.57, s * 0.20, s * 0.19, s * 0.60), 1.5, 1.5);
    } else if (kind == "prev") {
        p.drawRoundedRect(QRectF(s * 0.20, s * 0.22, s * 0.11, s * 0.56), 1.0, 1.0);
        QPolygonF tri;
        tri << QPointF(s * 0.78, s * 0.22)
            << QPointF(s * 0.35, s * 0.50)
            << QPointF(s * 0.78, s * 0.78);
        p.drawPolygon(tri);
    } else if (kind == "next") {
        p.drawRoundedRect(QRectF(s * 0.69, s * 0.22, s * 0.11, s * 0.56), 1.0, 1.0);
        QPolygonF tri;
        tri << QPointF(s * 0.22, s * 0.22)
            << QPointF(s * 0.65, s * 0.50)
            << QPointF(s * 0.22, s * 0.78);
        p.drawPolygon(tri);
    }
    p.end();
    return QIcon(px);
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
    slider->setFixedWidth(126);
    return slider;
}

QWidget* CreateControlRow(const QString& labelText, QWidget* control, QWidget* extra, QWidget* parent) {
    auto* rowWidget = new QWidget(parent);
    auto* row = new QHBoxLayout(rowWidget);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);

    auto* lbl = new QLabel(labelText, rowWidget);
    lbl->setObjectName("rowLabel");
    row->addWidget(lbl, 1);
    row->addWidget(control);
    if (extra) row->addWidget(extra);
    return rowWidget;
}

QPushButton* CreateColorSwatchBtn(QWidget* parent) {
    auto* btn = new QPushButton(parent);
    btn->setFixedSize(46, 26);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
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

// ─── Ambient blurred album-art background widget ────────────────────────────

AmbientBackdropWidget::AmbientBackdropWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground, false);
}

void AmbientBackdropWidget::SetBackdropImage(const QImage& source) {
    if (source.isNull()) {
        blurred_ = QImage();
    } else {
        // Fast multi-step soft blur: downscale to 12x12 -> smooth upscale happens in paintEvent
        QImage tiny = source.scaled(18, 18, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        blurred_ = tiny.scaled(96, 96, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    update();
}

void AmbientBackdropWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.fillRect(rect(), QColor(13, 16, 22));

    if (!blurred_.isNull()) {
        p.save();
        p.setOpacity(0.42);
        // Overscan so edges stay softly saturated like CSS inset: -20%; filter: blur(55px)
        QRect target = rect().adjusted(-rect().width() / 5, -rect().height() / 5,
                                       rect().width() / 5, rect().height() / 5);
        p.drawImage(target, blurred_);
        p.restore();

        // Darken smoothly to preserve contrast across all controls
        QLinearGradient shade(0, 0, 0, height());
        shade.setColorAt(0.0, QColor(11, 14, 20, 175));
        shade.setColorAt(0.5, QColor(11, 14, 20, 155));
        shade.setColorAt(1.0, QColor(10, 12, 18, 195));
        p.fillRect(rect(), shade);
    }
}

// ─── DockWidget ─────────────────────────────────────────────────────────────

DockWidget::DockWidget(
    SettingsStore& settingsStore,
    MediaController& mediaController,
    HttpServer& httpServer,
    TwirSync& twirSync,
    QWidget* parent
)
    : QWidget(parent),
      settingsStore_(settingsStore),
      mediaController_(mediaController),
      httpServer_(httpServer),
      twirSync_(twirSync) {
    overlayUrl_ = "http://127.0.0.1:" + std::to_string(httpServer_.Port()) + "/overlay.html";

    BuildUi();
    ApplyThemeStyle("#4bb8c9");
    RefreshFromSettings();
    RefreshMediaPreview();
    UpdateServerStatus();
    UpdateTwirStatus();

    progressTimer_ = new QTimer(this);
    progressTimer_->setInterval(250);
    connect(progressTimer_, &QTimer::timeout, this, &DockWidget::UpdateProgressTick);
    progressTimer_->start();
}

bool DockWidget::event(QEvent* e) {
    if (e && static_cast<int>(e->type()) == static_cast<int>(QEvent::User) + static_cast<int>(QEvent::Close)) {
        // Keep visibility strictly managed by parent OBSDock so reopening from the Docks menu works.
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

void DockWidget::ApplyThemeStyle(const std::string& accentHex) {
    std::string safeAccent = SettingsStore::NormalizeHexColor(accentHex, "#4bb8c9");
    if (safeAccent == lastAccentApplied_) return;
    lastAccentApplied_ = safeAccent;

    QString qss = QString(R"(
        QWidget#dockRoot {
            background: transparent;
            color: #f0f3f8;
            font-family: "Segoe UI", sans-serif;
            font-size: 12px;
        }
        QFrame#card {
            background: rgba(24, 28, 36, 188);
            border: 1px solid rgba(255, 255, 255, 23);
            border-radius: 16px;
        }
        QLabel#brandLabel {
            font-size: 16px;
            font-weight: 800;
            letter-spacing: 0.9px;
            color: #ffffff;
        }
        QLabel#sectionTitle {
            color: rgba(255, 255, 255, 138);
            font-size: 10px;
            font-weight: 700;
            letter-spacing: 0.8px;
            padding-left: 2px;
            margin-top: 6px;
        }
        QLabel#rowLabel {
            color: rgba(235, 240, 248, 224);
            font-size: 12px;
        }
        QLabel#trackTitle {
            font-size: 14px;
            font-weight: 700;
            color: #ffffff;
        }
        QLabel#trackArtist {
            font-size: 12px;
            color: rgba(255, 255, 255, 178);
        }
        QLabel#badgePlaying {
            font-size: 9px;
            font-weight: 700;
            color: #3fb950;
            border: 1px solid #3fb950;
            border-radius: 9px;
            padding: 1px 7px;
        }
        QLabel#badgePaused {
            font-size: 9px;
            font-weight: 700;
            color: #f78166;
            border: 1px solid #f78166;
            border-radius: 9px;
            padding: 1px 7px;
        }
        QLabel#timeText {
            color: rgba(255, 255, 255, 145);
            font-size: 10px;
        }
        QLabel#artBox {
            background: #141820;
            border-radius: 14px;
            font-size: 26px;
            color: rgba(255, 255, 255, 95);
        }
        QLabel#valueLabel {
            color: rgba(255, 255, 255, 178);
            font-size: 11px;
            min-width: 38px;
        }
        QLabel#serverOk {
            color: #3fb950;
            font-size: 11px;
            font-weight: 600;
        }
        QLabel#serverErr {
            color: #f85149;
            font-size: 11px;
            font-weight: 600;
        }
        QLabel#feedbackLabel {
            color: #79c0ff;
            font-size: 10px;
        }
        QPushButton {
            background: rgba(255, 255, 255, 20);
            border: 1px solid rgba(255, 255, 255, 38);
            border-radius: 10px;
            padding: 8px 12px;
            color: #ffffff;
            font-weight: 600;
        }
        QPushButton:hover {
            background: rgba(255, 255, 255, 36);
        }
        QPushButton:pressed {
            background: rgba(255, 255, 255, 48);
        }
        QPushButton#primaryBtn {
            background: rgba(255, 255, 255, 22);
            border: 1px solid rgba(255, 255, 255, 42);
            border-radius: 10px;
            padding: 9px 12px;
            color: #ffffff;
            font-weight: 700;
        }
        QPushButton#primaryBtn:hover {
            background: rgba(255, 255, 255, 38);
        }
        QPushButton#ctrlBtn {
            min-width: 36px;
            max-width: 36px;
            min-height: 36px;
            max-height: 36px;
            padding: 0;
            border-radius: 18px;
            background: rgba(255, 255, 255, 22);
            border: 1px solid rgba(255, 255, 255, 32);
            color: #ffffff;
            font-size: 13px;
        }
        QPushButton#ctrlBtn:hover {
            background: rgba(255, 255, 255, 42);
        }
        QPushButton#playBtn {
            min-width: 44px;
            max-width: 44px;
            min-height: 44px;
            max-height: 44px;
            padding: 0;
            border-radius: 22px;
            background: #ffffff;
            border: none;
            color: #111318;
            font-size: 15px;
        }
        QPushButton#playBtn:hover {
            background: #e6eaf2;
        }
        QComboBox {
            background: rgba(10, 12, 18, 175);
            border: 1px solid rgba(255, 255, 255, 38);
            border-radius: 8px;
            padding: 5px 10px;
            color: #ffffff;
            font-size: 12px;
        }
        QLineEdit {
            background: rgba(10, 12, 18, 175);
            border: 1px solid rgba(255, 255, 255, 38);
            border-radius: 8px;
            padding: 5px 9px;
            color: #ffffff;
            font-size: 12px;
        }
        QLineEdit:focus {
            border-color: %1;
        }
        QComboBox:hover {
            border-color: rgba(255, 255, 255, 72);
        }
        QComboBox::drop-down {
            border: none;
            width: 22px;
        }
        QComboBox QAbstractItemView {
            background: #141821;
            border: 1px solid rgba(255, 255, 255, 38);
            color: #ffffff;
            selection-background-color: %1;
            selection-color: #0d1016;
            outline: none;
        }
        QSlider::groove:horizontal {
            height: 4px;
            border-radius: 2px;
            background: rgba(255, 255, 255, 42);
        }
        QSlider::sub-page:horizontal {
            height: 4px;
            border-radius: 2px;
            background: %1;
        }
        QSlider::add-page:horizontal {
            height: 4px;
            border-radius: 2px;
            background: rgba(255, 255, 255, 42);
        }
        QSlider::handle:horizontal {
            width: 14px;
            height: 14px;
            margin: -5px 0;
            border-radius: 7px;
            background: %1;
            border: none;
        }
        QCheckBox {
            color: rgba(235, 240, 248, 224);
            spacing: 8px;
            font-size: 12px;
        }
        QCheckBox::indicator {
            width: 15px;
            height: 15px;
            border-radius: 4px;
            border: 1px solid rgba(255, 255, 255, 70);
            background: #ffffff;
        }
        QCheckBox::indicator:checked {
            background: #2f81f7;
            border-color: #58a6ff;
        }
        QProgressBar {
            background-color: rgba(255, 255, 255, 58);
            border: none;
            border-radius: 2px;
            max-height: 4px;
            min-height: 4px;
        }
        QProgressBar::chunk {
            background-color: %1;
            border-radius: 2px;
        }
        QScrollArea {
            border: none;
            background: transparent;
        }
        QScrollBar:vertical {
            width: 6px;
            background: transparent;
            margin: 4px 2px;
        }
        QScrollBar::handle:vertical {
            background: rgba(255, 255, 255, 50);
            border-radius: 3px;
            min-height: 28px;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0;
        }
    )").arg(ToQString(safeAccent));

    setStyleSheet(qss);
}

void DockWidget::BuildUi() {
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    backdrop_ = new AmbientBackdropWidget(this);
    auto* backdropLayout = new QVBoxLayout(backdrop_);
    backdropLayout->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(backdrop_);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setStyleSheet("background: transparent;");

    auto* root = new QWidget(scroll);
    root->setObjectName("dockRoot");
    auto* layout = new QVBoxLayout(root);
    layout->setContentsMargins(14, 14, 14, 16);
    layout->setSpacing(10);

    // Header
    auto* headerRow = new QHBoxLayout();
    auto* brandLabel = new QLabel("MUSIC DOCK", root);
    brandLabel->setObjectName("brandLabel");
    serverStatusLabel_ = new QLabel(root);
    headerRow->addWidget(brandLabel);
    headerRow->addStretch();
    headerRow->addWidget(serverStatusLabel_);
    layout->addLayout(headerRow);

    // ─── Player Preview Card ───
    auto* previewCard = CreateCard(root);
    auto* previewOuter = new QVBoxLayout(previewCard);
    previewOuter->setContentsMargins(14, 14, 14, 14);
    previewOuter->setSpacing(10);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(12);

    artLabel_ = new QLabel("♫", previewCard);
    artLabel_->setObjectName("artBox");
    artLabel_->setFixedSize(68, 68);
    artLabel_->setAlignment(Qt::AlignCenter);

    auto* infoCol = new QVBoxLayout();
    infoCol->setSpacing(3);
    titleLabel_ = new QLabel("Нет активного трека", previewCard);
    titleLabel_->setObjectName("trackTitle");
    artistLabel_ = new QLabel("—", previewCard);
    artistLabel_->setObjectName("trackArtist");

    auto* badgeRow = new QHBoxLayout();
    badgeRow->setSpacing(6);
    statusBadge_ = new QLabel("PAUSED", previewCard);
    statusBadge_->setObjectName("badgePaused");
    timeLabel_ = new QLabel("", previewCard);
    timeLabel_->setObjectName("timeText");
    badgeRow->addWidget(statusBadge_);
    badgeRow->addWidget(timeLabel_);
    badgeRow->addStretch();

    infoCol->addWidget(titleLabel_);
    infoCol->addWidget(artistLabel_);
    infoCol->addSpacing(2);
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
    ctrlRow->setSpacing(14);
    ctrlRow->addStretch();
    auto* prevBtn = new QPushButton(previewCard);
    prevBtn->setObjectName("ctrlBtn");
    prevBtn->setFixedSize(36, 36);
    prevBtn->setIcon(MakeMediaIcon("prev", QColor(255, 255, 255), 16));
    prevBtn->setIconSize(QSize(16, 16));
    prevBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,24); border: 1px solid rgba(255,255,255,36); border-radius: 18px; padding: 0; }"
        "QPushButton:hover { background-color: rgba(255,255,255,44); }"
    );
    playPauseBtn_ = new QPushButton(previewCard);
    playPauseBtn_->setObjectName("playBtn");
    playPauseBtn_->setFixedSize(44, 44);
    playPauseBtn_->setIcon(MakeMediaIcon("play", QColor(17, 19, 24), 20));
    playPauseBtn_->setIconSize(QSize(20, 20));
    playPauseBtn_->setStyleSheet(
        "QPushButton { background-color: #ffffff; border: none; border-radius: 22px; padding: 0; }"
        "QPushButton:hover { background-color: #e6eaf2; }"
    );
    auto* nextBtn = new QPushButton(previewCard);
    nextBtn->setObjectName("ctrlBtn");
    nextBtn->setFixedSize(36, 36);
    nextBtn->setIcon(MakeMediaIcon("next", QColor(255, 255, 255), 16));
    nextBtn->setIconSize(QSize(16, 16));
    nextBtn->setStyleSheet(
        "QPushButton { background-color: rgba(255,255,255,24); border: 1px solid rgba(255,255,255,36); border-radius: 18px; padding: 0; }"
        "QPushButton:hover { background-color: rgba(255,255,255,44); }"
    );
    ctrlRow->addWidget(prevBtn);
    ctrlRow->addWidget(playPauseBtn_);
    ctrlRow->addWidget(nextBtn);
    ctrlRow->addStretch();
    previewOuter->addLayout(ctrlRow);

    connect(prevBtn, &QPushButton::clicked, this, [this]() { mediaController_.SendCommand("prev"); });
    connect(playPauseBtn_, &QPushButton::clicked, this, [this]() { mediaController_.SendCommand("playpause"); });
    connect(nextBtn, &QPushButton::clicked, this, [this]() { mediaController_.SendCommand("next"); });

    layout->addWidget(previewCard);

    // ─── Source & Blacklist Card ───
    layout->addWidget(CreateSectionTitle("ИСТОЧНИК И ЧЁРНЫЙ СПИСОК", root));
    auto* sourceCard = CreateCard(root);
    auto* sourceLayout = new QVBoxLayout(sourceCard);
    sourceLayout->setContentsMargins(14, 14, 14, 14);
    sourceLayout->setSpacing(10);

    sourceCombo_ = new QComboBox(sourceCard);
    sourceCombo_->addItem("Авто (приоритет активному)", "auto");
    connect(sourceCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        std::string selected = sourceCombo_->itemData(idx).toString().toStdString();
        PushSettingsPatch({{"source", selected}});
    });
    sourceLayout->addWidget(sourceCombo_);

    blacklistLayout_ = new QVBoxLayout();
    blacklistLayout_->setSpacing(6);
    sourceLayout->addLayout(blacklistLayout_);

    layout->addWidget(sourceCard);

    // ─── Appearance Card ───
    layout->addWidget(CreateSectionTitle("ОФОРМЛЕНИЕ", root));
    auto* styleCard = CreateCard(root);
    auto* styleLayout = new QVBoxLayout(styleCard);
    styleLayout->setContentsMargins(14, 14, 14, 14);
    styleLayout->setSpacing(10);

    themeCombo_ = new QComboBox(styleCard);
    themeCombo_->addItem("Стекло (Aura)", "aura");
    themeCombo_->addItem("Винил", "vinyl");
    themeCombo_->addItem("Минимализм", "minimal");
    themeCombo_->addItem("Капсула (Pill)", "pill");
    themeCombo_->addItem("Карточка (Glass Card)", "card");
    themeCombo_->addItem("Тонкая полоса (Frost Bar)", "bar");
    themeCombo_->addItem("Размытая обложка (Backdrop)", "backdrop");
    themeCombo_->addItem("Выступающая обложка (Float)", "float");
    styleLayout->addWidget(CreateControlRow("Тема", themeCombo_, nullptr, styleCard));

    cornerCombo_ = new QComboBox(styleCard);
    cornerCombo_->addItem("Слева снизу", "bl");
    cornerCombo_->addItem("Справа снизу", "br");
    cornerCombo_->addItem("Слева сверху", "tl");
    cornerCombo_->addItem("Справа сверху", "tr");
    styleLayout->addWidget(CreateControlRow("Угол экрана", cornerCombo_, nullptr, styleCard));

    auto addSliderRow = [&](const QString& label, int min, int max, int val, QSlider*& slider, QLabel*& valLbl) {
        slider = CreateSlider(min, max, val, styleCard);
        valLbl = new QLabel(styleCard);
        valLbl->setObjectName("valueLabel");
        valLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        styleLayout->addWidget(CreateControlRow(label, slider, valLbl, styleCard));
    };

    addSliderRow("Отступ X", 0, 300, 24, marginXSlider_, marginXVal_);
    addSliderRow("Отступ Y", 0, 300, 24, marginYSlider_, marginYVal_);
    addSliderRow("Масштаб", 50, 200, 100, scaleSlider_, scaleVal_);
    addSliderRow("Ширина", 220, 800, 400, widthSlider_, widthVal_);
    addSliderRow("Скругление", 0, 50, 20, radiusSlider_, radiusVal_);
    addSliderRow("Прозрачность", 0, 100, 80, opacitySlider_, opacityVal_);
    addSliderRow("Яркость", 20, 150, 100, brightnessSlider_, brightnessVal_);

    bgColorBtn_ = CreateColorSwatchBtn(styleCard);
    accentColorBtn_ = CreateColorSwatchBtn(styleCard);
    styleLayout->addWidget(CreateControlRow("Цвет фона", bgColorBtn_, nullptr, styleCard));
    styleLayout->addWidget(CreateControlRow("Акцент вручную", accentColorBtn_, nullptr, styleCard));

    auto addRightCheck = [&](QVBoxLayout* parentLayout, const QString& label, QCheckBox*& cb, QWidget* card) {
        cb = new QCheckBox(card);
        cb->setFixedSize(17, 17);
        parentLayout->addWidget(CreateControlRow(label, cb, nullptr, card));
    };

    addRightCheck(styleLayout, "Авто-акцент из обложки", autoAccentCheck_, styleCard);
    addRightCheck(styleLayout, "Свечение Ambilight", ambilightCheck_, styleCard);
    addRightCheck(styleLayout, "Анимированный эквалайзер", equalizerCheck_, styleCard);
    addRightCheck(styleLayout, "Прогресс-бар и таймер", progressCheck_, styleCard);

    layout->addWidget(styleCard);

    // ─── Visibility & Animation Card ───
    layout->addWidget(CreateSectionTitle("ПОКАЗ И АНИМАЦИЯ", root));
    auto* visCard = CreateCard(root);
    auto* visLayout = new QVBoxLayout(visCard);
    visLayout->setContentsMargins(14, 14, 14, 14);
    visLayout->setSpacing(10);

    addRightCheck(visLayout, "Авто-скрытие", autoShowCheck_, visCard);

    durationCombo_ = new QComboBox(visCard);
    durationCombo_->addItem("3 секунды", 3);
    durationCombo_->addItem("5 секунд", 5);
    durationCombo_->addItem("10 секунд", 10);
    durationCombo_->addItem("Всегда", 0);
    visLayout->addWidget(CreateControlRow("Время показа", durationCombo_, nullptr, visCard));

    animDirCombo_ = new QComboBox(visCard);
    animDirCombo_->addItem("Авто (от края)", "auto");
    animDirCombo_->addItem("Слева", "left");
    animDirCombo_->addItem("Справа", "right");
    animDirCombo_->addItem("Снизу", "bottom");
    animDirCombo_->addItem("Сверху", "top");
    visLayout->addWidget(CreateControlRow("Направление", animDirCombo_, nullptr, visCard));

    addRightCheck(visLayout, "Анимация смены трека", trackAnimCheck_, visCard);

    auto* addOverlayBtn = new QPushButton("+ Добавить оверлей в сцену", visCard);
    addOverlayBtn->setObjectName("primaryBtn");
    auto* testBtn = new QPushButton("Показать оверлей (тест)", visCard);
    auto* copyBtn = new QPushButton("Скопировать ссылку Overlay", visCard);
    visLayout->addSpacing(2);
    visLayout->addWidget(addOverlayBtn);
    visLayout->addWidget(testBtn);
    visLayout->addWidget(copyBtn);

    actionFeedbackLabel_ = new QLabel("", visCard);
    actionFeedbackLabel_->setObjectName("feedbackLabel");
    actionFeedbackLabel_->setAlignment(Qt::AlignCenter);
    visLayout->addWidget(actionFeedbackLabel_);

    connect(addOverlayBtn, &QPushButton::clicked, this, &DockWidget::AddOrUpdateOverlaySource);
    connect(testBtn, &QPushButton::clicked, this, [this]() {
        httpServer_.BroadcastTest();
        actionFeedbackLabel_->setText("Тестовый показ отправлен");
    });
    connect(copyBtn, &QPushButton::clicked, this, &DockWidget::CopyOverlayUrl);

    layout->addWidget(visCard);

    // ─── Twir (!трек) Card ───
    layout->addWidget(CreateSectionTitle("TWIR (!ТРЕК)", root));
    auto* twirCard = CreateCard(root);
    auto* twirLayout = new QVBoxLayout(twirCard);
    twirLayout->setContentsMargins(14, 14, 14, 14);
    twirLayout->setSpacing(10);

    auto* twirHdr = new QHBoxLayout();
    auto* twirTitle = new QLabel("Статус подключения", twirCard);
    twirTitle->setObjectName("rowLabel");
    twirStatusLabel_ = new QLabel("● Не подключён", twirCard);
    twirStatusLabel_->setObjectName("serverErr");
    twirHdr->addWidget(twirTitle);
    twirHdr->addStretch();
    twirHdr->addWidget(twirStatusLabel_);
    twirLayout->addLayout(twirHdr);

    twirSyncedLabel_ = new QLabel("", twirCard);
    twirSyncedLabel_->setStyleSheet("color: rgba(255,255,255,148); font-size: 11px;");
    twirSyncedLabel_->setWordWrap(true);
    twirLayout->addWidget(twirSyncedLabel_);

    addRightCheck(twirLayout, "Синхронизировать трек", twirEnabledCheck_, twirCard);

    twirFormatEdit_ = new QLineEdit(twirCard);
    twirFormatEdit_->setPlaceholderText("{artist} — {title}");
    twirFormatEdit_->setFixedWidth(165);
    twirLayout->addWidget(CreateControlRow("Шаблон", twirFormatEdit_, nullptr, twirCard));

    twirPausedEdit_ = new QLineEdit(twirCard);
    twirPausedEdit_->setPlaceholderText("Сейчас ничего не играет");
    twirPausedEdit_->setFixedWidth(165);
    twirLayout->addWidget(CreateControlRow("На паузе", twirPausedEdit_, nullptr, twirCard));

    auto* twirBtnRow = new QHBoxLayout();
    twirBtnRow->setSpacing(8);
    twirConnectBtn_ = new QPushButton("Подключить Twir", twirCard);
    twirConnectBtn_->setObjectName("primaryBtn");
    twirSyncBtn_ = new QPushButton("Обновить", twirCard);
    twirBtnRow->addWidget(twirConnectBtn_, 1);
    twirBtnRow->addWidget(twirSyncBtn_);
    twirLayout->addLayout(twirBtnRow);

    connect(twirEnabledCheck_, &QCheckBox::toggled, this, [this](bool v) {
        if (updatingUi_) return;
        PushSettingsPatch({{"twirEnabled", v}});
        if (v) twirSync_.ForceResync(mediaController_.GetState());
    });
    connect(twirFormatEdit_, &QLineEdit::editingFinished, this, [this]() {
        if (updatingUi_) return;
        PushSettingsPatch({{"twirFormat", twirFormatEdit_->text().toStdString()}});
        twirSync_.ForceResync(mediaController_.GetState());
    });
    connect(twirPausedEdit_, &QLineEdit::editingFinished, this, [this]() {
        if (updatingUi_) return;
        PushSettingsPatch({{"twirPausedText", twirPausedEdit_->text().toStdString()}});
        twirSync_.ForceResync(mediaController_.GetState());
    });
    connect(twirConnectBtn_, &QPushButton::clicked, this, [this]() {
        TwirStatus st = twirSync_.GetStatus();
        if (st.connected) {
            twirSync_.Disconnect();
        } else {
            std::string url = twirSync_.BeginOAuthFlow(httpServer_.Port());
            QDesktopServices::openUrl(QUrl(ToQString(url)));
            actionFeedbackLabel_->setText("Откройте браузер и подтвердите доступ Twir");
        }
    });
    connect(twirSyncBtn_, &QPushButton::clicked, this, [this]() {
        twirSync_.ForceResync(mediaController_.GetState());
    });

    layout->addWidget(twirCard);
    layout->addStretch();

    scroll->setWidget(root);
    backdropLayout->addWidget(scroll);
    outerLayout->addWidget(backdrop_);

    // Wire style controls
    connect(themeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updatingUi_ || idx < 0) return;
        std::string theme = themeCombo_->itemData(idx).toString().toStdString();
        json patch = {{"theme", theme}};
        if (theme == "aura") {
            patch["bgColor"] = "#161b22"; patch["opacity"] = 80; patch["borderRadius"] = 20; patch["width"] = 400;
        } else if (theme == "vinyl") {
            patch["bgColor"] = "#141416"; patch["opacity"] = 78; patch["borderRadius"] = 50; patch["width"] = 420;
        } else if (theme == "minimal") {
            patch["bgColor"] = "#101216"; patch["opacity"] = 60; patch["borderRadius"] = 6; patch["width"] = 380;
        } else if (theme == "pill") {
            patch["bgColor"] = "#0d0f14"; patch["opacity"] = 88; patch["borderRadius"] = 40; patch["width"] = 340;
        } else if (theme == "card") {
            patch["bgColor"] = "#161b22"; patch["opacity"] = 74; patch["borderRadius"] = 22; patch["width"] = 220;
        } else if (theme == "bar") {
            patch["bgColor"] = "#161b22"; patch["opacity"] = 74; patch["borderRadius"] = 16; patch["width"] = 460;
        } else if (theme == "backdrop") {
            patch["bgColor"] = "#101218"; patch["opacity"] = 72; patch["borderRadius"] = 22; patch["width"] = 420;
        } else if (theme == "float") {
            patch["bgColor"] = "#161b22"; patch["opacity"] = 76; patch["borderRadius"] = 20; patch["width"] = 400;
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

void DockWidget::UpdateColorSwatchButton(QPushButton* btn, const std::string& hexColor) {
    QPixmap px(34, 16);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(QColor(ToQString(hexColor)));
    p.setPen(QPen(QColor(255, 255, 255, 85), 1));
    p.drawRoundedRect(QRectF(1, 3, 32, 10), 2, 2);
    p.end();

    btn->setText("");
    btn->setIcon(QIcon(px));
    btn->setIconSize(QSize(34, 16));
    btn->setToolTip(ToQString(hexColor));
    btn->setStyleSheet(
        "QPushButton { background: rgba(10, 12, 18, 185); border: 1px solid rgba(255,255,255,44); "
        "border-radius: 7px; padding: 0; }"
        "QPushButton:hover { border-color: rgba(255,255,255,95); }"
    );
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

    UpdateColorSwatchButton(bgColorBtn_, s.bgColor);
    UpdateColorSwatchButton(accentColorBtn_, s.accentColor);
    accentColorBtn_->setEnabled(!s.autoAccent);

    autoAccentCheck_->setChecked(s.autoAccent);
    ambilightCheck_->setChecked(s.ambilight);
    equalizerCheck_->setChecked(s.showEqualizer);
    progressCheck_->setChecked(s.showProgress);
    autoShowCheck_->setChecked(s.autoShow);
    trackAnimCheck_->setChecked(s.trackChangeAnim);

    if (twirEnabledCheck_) twirEnabledCheck_->setChecked(s.twirEnabled);
    if (twirFormatEdit_ && !twirFormatEdit_->hasFocus()) twirFormatEdit_->setText(ToQString(s.twirFormat));
    if (twirPausedEdit_ && !twirPausedEdit_->hasFocus()) twirPausedEdit_->setText(ToQString(s.twirPausedText));

    updatingUi_ = false;

    std::string effAccent = s.autoAccent ? lastState_.accentColor : s.accentColor;
    ApplyThemeStyle(effAccent);

    RebuildBlacklistUi(lastState_.availableApps, s);
}

void DockWidget::RebuildBlacklistUi(const std::vector<AppInfo>& apps, const Settings& settings) {
    QString sig = BuildAppsSignature(apps, settings);
    if (sig == lastAppsSignature_) return;
    lastAppsSignature_ = sig;

    updatingUi_ = true;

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

    while (QLayoutItem* item = blacklistLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }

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
        auto* emptyLbl = new QLabel("Активные плееры не обнаружены", this);
        emptyLbl->setStyleSheet("color: rgba(255,255,255,110); font-size: 11px;");
        blacklistLayout_->addWidget(emptyLbl);
    } else {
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
    playPauseBtn_->setText("");
    playPauseBtn_->setIcon(MakeMediaIcon(isPlaying ? "pause" : "play", QColor(17, 19, 24), 20));

    std::string effectiveAccent = settings.autoAccent ? lastState_.accentColor : settings.accentColor;
    ApplyThemeStyle(effectiveAccent);

    if (lastState_.artVersion != lastArtVersion_) {
        lastArtVersion_ = lastState_.artVersion;
        if (lastState_.hasArt) {
            ArtData art = mediaController_.GetArt();
            QImage img;
            if (!art.bytes.empty() && img.loadFromData(art.bytes.data(), static_cast<int>(art.bytes.size()))) {
                QPixmap rounded = MakeRoundedCover(QPixmap::fromImage(img), 68, 14);
                artLabel_->setPixmap(rounded);
                artLabel_->setText("");
                if (backdrop_) backdrop_->SetBackdropImage(img);
            } else {
                artLabel_->setPixmap(QPixmap());
                artLabel_->setText("♫");
                if (backdrop_) backdrop_->SetBackdropImage(QImage());
            }
        } else {
            artLabel_->setPixmap(QPixmap());
            artLabel_->setText("♫");
            if (backdrop_) backdrop_->SetBackdropImage(QImage());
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
        serverStatusLabel_->setText("● Онлайн");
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
        actionFeedbackLabel_->setText("Скопировано: " + ToQString(overlayUrl_));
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

void DockWidget::UpdateTwirStatus() {
    if (!twirStatusLabel_ || !twirConnectBtn_ || !twirSyncedLabel_) return;
    TwirStatus st = twirSync_.GetStatus();
    if (st.connected) {
        twirStatusLabel_->setObjectName(st.lastError.empty() ? "serverOk" : "serverErr");
        twirStatusLabel_->setText("● " + ToQString(st.statusText));
        twirStatusLabel_->setToolTip(ToQString(st.lastError));
        twirConnectBtn_->setText("Отключить Twir");
        twirSyncBtn_->setEnabled(true);
        if (!st.lastSyncedText.empty()) {
            twirSyncedLabel_->setText("В чате !трек → " + ToQString(st.lastSyncedText));
        } else if (!st.lastError.empty()) {
            twirSyncedLabel_->setText("Ошибка: " + ToQString(st.lastError));
        } else {
            twirSyncedLabel_->setText("Переменная: " + ToQString(st.variableName));
        }
    } else {
        twirStatusLabel_->setObjectName("serverErr");
        twirStatusLabel_->setText("● " + ToQString(st.statusText));
        twirStatusLabel_->setToolTip(ToQString(st.lastError));
        twirConnectBtn_->setText("Подключить Twir");
        twirSyncBtn_->setEnabled(false);
        twirSyncedLabel_->setText(st.lastError.empty()
            ? "Войдите через браузер (OAuth PKCE) — переменная current_track обновится автоматически."
            : ToQString(st.lastError));
    }
    twirStatusLabel_->style()->unpolish(twirStatusLabel_);
    twirStatusLabel_->style()->polish(twirStatusLabel_);
}

void DockWidget::OnExternalStateChanged() {
    RefreshMediaPreview();
}

void DockWidget::OnExternalSettingsChanged() {
    RefreshFromSettings();
    RefreshMediaPreview();
}

void DockWidget::OnExternalTwirStatusChanged() {
    UpdateTwirStatus();
}

} // namespace obs_music_dock
