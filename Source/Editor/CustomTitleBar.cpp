#include "Editor/CustomTitleBar.hpp"
#include "Editor/MaterialIcons.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenuBar>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QStyleOption>

namespace Pi {

class WindowControlButton final : public QPushButton {
public:
    enum class IconKind {
        Minimize,
        Maximize,
        Restore,
        Close
    };

    explicit WindowControlButton(IconKind kind, QWidget* parent = nullptr)
        : QPushButton(parent), kind_(kind) {
        setFixedSize(44, 30);
        setCursor(Qt::ArrowCursor);
        setFocusPolicy(Qt::NoFocus);
        setFlat(true);
        setAttribute(Qt::WA_Hover, true);
    }

    void SetIconKind(IconKind kind) {
        if (kind_ != kind) {
            kind_ = kind;
            update();
        }
    }

protected:
    void enterEvent(QEnterEvent* event) override {
        hovered_ = true;
        update();
        QPushButton::enterEvent(event);
    }

    void leaveEvent(QEvent* event) override {
        hovered_ = false;
        pressed_ = false;
        update();
        QPushButton::leaveEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        pressed_ = true;
        update();
        QPushButton::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        pressed_ = false;
        update();
        QPushButton::mouseReleaseEvent(event);
    }

    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);

        if (kind_ == IconKind::Close) {
            if (pressed_) {
                p.fillRect(rect(), QColor(0xa6, 0x24, 0x1a));
            } else if (hovered_) {
                p.fillRect(rect(), QColor(0xc4, 0x2b, 0x1c));
            }
        } else if (pressed_) {
            p.fillRect(rect(), QColor(0x32, 0x35, 0x3d));
        } else if (hovered_) {
            p.fillRect(rect(), QColor(0x28, 0x2b, 0x31));
        }

        const QColor fg = (kind_ == IconKind::Close && hovered_)
            ? QColor(0xff, 0xff, 0xff)
            : QColor(0xc8, 0xcc, 0xd4);

        const char* iconName = "close";
        int iconSz = 14;
        switch (kind_) {
        case IconKind::Minimize: iconName = "minimize";    iconSz = 15; break;
        case IconKind::Maximize: iconName = "crop_square"; iconSz = 13; break;
        case IconKind::Restore:  iconName = "filter_none"; iconSz = 12; break;
        case IconKind::Close:    iconName = "close";       iconSz = 15; break;
        }
        const QPixmap pm = MaterialIcons::Pixmap(iconName, fg, iconSz);
        const int x = (width() - iconSz) / 2;
        const int y = (height() - iconSz) / 2;
        p.drawPixmap(QRect(x, y, iconSz, iconSz), pm);
    }

private:
    IconKind kind_;
    bool hovered_ = false;
    bool pressed_ = false;
};

namespace {

class EngineMarkWidget final : public QWidget {
public:
    explicit EngineMarkWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(30, 30);
        const QStringList candidates{
            QCoreApplication::applicationDirPath() + "/Resources/pi_logo.png",
            QDir::currentPath() + "/Source/Editor/Resources/pi_logo.png"
        };
        for (const QString& path : candidates) {
            if (logo_.load(path)) break;
        }
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRectF box(6.0, 6.0, 18.0, 18.0);
        if (!logo_.isNull()) {
            QPainterPath clip;
            clip.addRoundedRect(box, 4.0, 4.0);
            p.setClipPath(clip);
            p.drawPixmap(box.toRect(), logo_);
            return;
        }
        p.setBrush(QColor(0x39, 0x75, 0xd6));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(box, 4.0, 4.0);

        QFont f = font();
        f.setBold(true);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(QColor(0xff, 0xff, 0xff));
        p.drawText(rect(), Qt::AlignCenter, QString::fromUtf8("\xCF\x80"));
    }

private:
    QPixmap logo_;
};

} // namespace

CustomTitleBar::CustomTitleBar(QWidget* parent)
    : QWidget(parent) {
    setObjectName("CustomTitleBar");
    setFixedHeight(32);
    setAttribute(Qt::WA_StyledBackground, true);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Left menu strip (UE5-style #232323 surface blending into menus)
    auto* leftStrip = new QWidget(this);
    leftStrip->setObjectName("TitleBarMenuStrip");
    leftStrip->setFixedHeight(32);
    leftStrip->setAttribute(Qt::WA_StyledBackground, true);
    auto* leftLayout = new QHBoxLayout(leftStrip);
    leftLayout->setContentsMargins(4, 0, 14, 0);
    leftLayout->setSpacing(2);

    auto* mark = new EngineMarkWidget(leftStrip);
    leftLayout->addWidget(mark);

    menuBar_ = new QMenuBar(leftStrip);
    menuBar_->setObjectName("TitleBarMenuBar");
    menuBar_->setNativeMenuBar(false);
    leftLayout->addWidget(menuBar_);

    // Right darker drag strip (project/scene name + crisp window controls)
    rightStrip_ = new QWidget(this);
    rightStrip_->setObjectName("TitleBarDragStrip");
    rightStrip_->setFixedHeight(32);
    rightStrip_->setAttribute(Qt::WA_StyledBackground, true);
    auto* rightLayout = new QHBoxLayout(rightStrip_);
    rightLayout->setContentsMargins(12, 0, 0, 0);
    rightLayout->setSpacing(0);

    rightLayout->addStretch(1);

    titleLabel_ = new QLabel(rightStrip_);
    titleLabel_->setObjectName("TitleBarSceneLabel");
    titleLabel_->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
    rightLayout->addWidget(titleLabel_);

    rightLayout->addSpacing(14);

    minimizeBtn_ = new WindowControlButton(WindowControlButton::IconKind::Minimize, rightStrip_);
    maximizeBtn_ = new WindowControlButton(WindowControlButton::IconKind::Maximize, rightStrip_);
    closeBtn_ = new WindowControlButton(WindowControlButton::IconKind::Close, rightStrip_);

    minimizeBtn_->setToolTip("Minimize");
    maximizeBtn_->setToolTip("Maximize");
    closeBtn_->setToolTip("Close");

    connect(minimizeBtn_, &QPushButton::clicked, this, &CustomTitleBar::minimizeRequested);
    connect(maximizeBtn_, &QPushButton::clicked, this, &CustomTitleBar::maximizeRestoreRequested);
    connect(closeBtn_, &QPushButton::clicked, this, &CustomTitleBar::closeRequested);

    rightLayout->addWidget(minimizeBtn_);
    rightLayout->addWidget(maximizeBtn_);
    rightLayout->addWidget(closeBtn_);

    root->addWidget(leftStrip, 0);
    root->addWidget(rightStrip_, 1);

    setStyleSheet(R"(
        #CustomTitleBar {
            background-color: #0c0d0c;
            border-bottom: 1px solid #222422;
        }
        #TitleBarMenuStrip {
            background-color: #141514;
            border-right: 1px solid #1e201e;
        }
        #TitleBarDragStrip {
            background-color: #0c0d0c;
        }
        #TitleBarMenuBar {
            background: transparent;
            border: none;
            color: #e4e7ee;
            font-family: "Segoe UI", sans-serif;
            font-size: 12px;
            font-weight: 500;
            padding: 0px;
            margin: 0px;
        }
        #TitleBarMenuBar::item {
            background: transparent;
            border: none;
            padding: 6px 10px;
            margin: 0px;
            border-radius: 4px;
        }
        #TitleBarMenuBar::item:selected {
            background-color: #1a1a1a;
            color: #ffffff;
        }
        #TitleBarMenuBar::item:pressed {
            background-color: #3975d6;
            color: #ffffff;
        }
        #TitleBarSceneLabel {
            color: #b4bac6;
            font-family: "Segoe UI", sans-serif;
            font-size: 12px;
            font-weight: 500;
            padding: 0 2px;
        }
    )");
}

void CustomTitleBar::SetTitleText(const QString& text) {
    if (titleLabel_) {
        titleLabel_->setText(text);
    }
}

void CustomTitleBar::SetMaximized(bool maximized) {
    if (maximizeBtn_) {
        maximizeBtn_->SetIconKind(
            maximized ? WindowControlButton::IconKind::Restore : WindowControlButton::IconKind::Maximize);
        maximizeBtn_->setToolTip(maximized ? "Restore" : "Maximize");
    }
}

bool CustomTitleBar::IsDraggableAt(const QPoint& localPos) const {
    if (!rect().contains(localPos)) {
        return false;
    }

    // Never treat window control buttons as draggable.
    const auto isOver = [this, &localPos](const QWidget* w) {
        if (!w || !w->isVisible()) return false;
        const QPoint p = w->mapFrom(this, localPos);
        return w->rect().contains(p);
    };

    if (isOver(minimizeBtn_) || isOver(maximizeBtn_) || isOver(closeBtn_)) {
        return false;
    }

    // Treat actual menu item rects as clickable, empty space beside them as draggable.
    if (menuBar_) {
        const QPoint menuPos = menuBar_->mapFrom(this, localPos);
        if (menuBar_->rect().contains(menuPos) && menuBar_->actionAt(menuPos) != nullptr) {
            return false;
        }
    }

    return true;
}

} // namespace Pi
