#include "Editor/SplashScreen.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QProgressBar>
#include <QScreen>
#include <QVBoxLayout>

namespace Pi {

SplashScreen::SplashScreen(QWidget* parent)
    : QWidget(parent) {
    setWindowFlags(Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFixedSize(520, 290);

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect avail = screen->availableGeometry();
        move(avail.center() - rect().center());
    }

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(32, 30, 32, 26);
    root->setSpacing(10);

    // Top row: Pi emblem + title
    auto* brandRow = new QHBoxLayout();
    brandRow->setSpacing(16);

    auto* logo = new QLabel();
    logo->setFixedSize(56, 56);
    logo->setAlignment(Qt::AlignCenter);
    {
        QPixmap src;
        const QStringList candidates{
            QCoreApplication::applicationDirPath() + "/Resources/pi_logo.png",
            QDir::currentPath() + "/Source/Editor/Resources/pi_logo.png"
        };
        for (const QString& path : candidates) {
            if (src.load(path)) break;
        }
        if (!src.isNull()) {
            const int dprSz = 112;
            QPixmap rounded(dprSz, dprSz);
            rounded.fill(Qt::transparent);
            QPainter lp(&rounded);
            lp.setRenderHint(QPainter::Antialiasing, true);
            lp.setRenderHint(QPainter::SmoothPixmapTransform, true);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(0, 0, dprSz, dprSz), 24.0, 24.0);
            lp.setClipPath(clip);
            lp.drawPixmap(QRect(0, 0, dprSz, dprSz), src);
            lp.end();
            rounded.setDevicePixelRatio(2.0);
            logo->setPixmap(rounded);
        } else {
            logo->setText(QString::fromUtf8("\xCF\x80"));
            logo->setStyleSheet(
                "background: #3975d6; color: #ffffff; font-size: 32px; font-weight: 700;"
                "border-radius: 12px;");
        }
    }

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(0);
    titleCol->setAlignment(Qt::AlignVCenter);
    auto* title = new QLabel("Pi Engine");
    title->setStyleSheet("color: #f4f6fb; font-size: 28px; font-weight: 700;");
    titleCol->addWidget(title);

    brandRow->addWidget(logo);
    brandRow->addLayout(titleCol, 1);
    root->addLayout(brandRow);

    root->addStretch(1);

    statusLabel_ = new QLabel("Starting Pi Engine...");
    statusLabel_->setStyleSheet("color: #dce2ee; font-size: 12px; font-weight: 600;");
    root->addWidget(statusLabel_);

    progressBar_ = new QProgressBar();
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setTextVisible(false);
    progressBar_->setFixedHeight(6);
    progressBar_->setStyleSheet(
        "QProgressBar { background: #1a1a1a; border: none; border-radius: 3px; }"
        "QProgressBar::chunk { background: #3975d6; border-radius: 3px; }");
    root->addWidget(progressBar_);

    detailLabel_ = new QLabel("Preparing subsystems...");
    detailLabel_->setStyleSheet("color: #707b91; font-size: 11px;");
    root->addWidget(detailLabel_);
}

void SplashScreen::SetProgress(int percent, const QString& statusText) {
    progressBar_->setValue(qBound(0, percent, 100));
    statusLabel_->setText(statusText);
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void SplashScreen::SetDetail(const QString& detailText) {
    detailLabel_->setText(detailText);
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void SplashScreen::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF r = rect().adjusted(1, 1, -1, -1);
    p.setBrush(QColor(0x0c, 0x0d, 0x0c, 255));
    p.setPen(QPen(QColor(0x22, 0x24, 0x22), 1.0));
    p.drawRoundedRect(r, 14.0, 14.0);

    // Subtle top accent bar
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x39, 0x75, 0xd6));
    p.drawRoundedRect(QRectF(32, 1, 90, 3), 1.5, 1.5);
}

} // namespace Pi
