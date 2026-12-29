#include "Editor/ProfilerWidget.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#endif

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Pi {

class ProfilerGraphWidget : public QWidget {
public:
    explicit ProfilerGraphWidget(ProfilerWidget* owner)
        : QWidget(owner), owner_(owner) {
        setMinimumHeight(110);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const int W = width();
        const int H = height();
        p.fillRect(rect(), QColor("#11151E"));

        const int padTop = 10;
        const int padBottom = 18;
        const int padLeft = 42;
        const int padRight = 10;
        const int gw = std::max(10, W - padLeft - padRight);
        const int gh = std::max(10, H - padTop - padBottom);

        // Auto-scale max ms smoothly with floor at 36ms so 60fps & 30fps lines are clear
        float maxMs = 36.0f;
        for (const auto& s : owner_->samples_) {
            maxMs = std::max(maxMs, s.frameMs * 1.15f);
        }
        maxMs = std::min(maxMs, 200.0f);

        auto msToY = [&](float ms) {
            const float f = std::clamp(ms / maxMs, 0.0f, 1.0f);
            return padTop + gh - static_cast<int>(std::round(f * gh));
        };

        // Background chart frame
        p.setPen(QColor("#20283A"));
        p.setBrush(QColor("#141923"));
        p.drawRect(padLeft, padTop, gw, gh);

        // Reference dashed lines (16.67ms = 60 FPS, 33.33ms = 30 FPS)
        QFont small = p.font();
        small.setPixelSize(10);
        p.setFont(small);

        auto drawRefLine = [&](float ms, const QColor& col, const QString& label) {
            if (ms > maxMs) return;
            const int y = msToY(ms);
            QPen pen(col, 1.0, Qt::DashLine);
            p.setPen(pen);
            p.drawLine(padLeft, y, padLeft + gw, y);
            p.setPen(col.lighter(130));
            p.drawText(QRect(0, y - 7, padLeft - 4, 14), Qt::AlignRight | Qt::AlignVCenter, label);
        };
        drawRefLine(16.67f, QColor("#2FA370"), "16.7ms");
        drawRefLine(33.33f, QColor("#C98A2B"), "33.3ms");

        // Scrolling bar chart
        const auto& samples = owner_->samples_;
        if (!samples.empty()) {
            const float barW = static_cast<float>(gw) / static_cast<float>(ProfilerWidget::kMaxSamples);
            const size_t offset = ProfilerWidget::kMaxSamples > samples.size()
                ? (ProfilerWidget::kMaxSamples - samples.size())
                : 0;
            for (size_t i = 0; i < samples.size(); ++i) {
                const float ms = samples[i].frameMs;
                const int x = padLeft + static_cast<int>(std::floor((offset + i) * barW));
                const int w = std::max(1, static_cast<int>(std::ceil(barW)));
                const int y = msToY(ms);
                const int bh = std::max(1, (padTop + gh) - y);
                QColor col("#37B87E");
                if (ms >= 33.3f) col = QColor("#E05A5A");
                else if (ms >= 16.7f) col = QColor("#E0A83B");
                p.fillRect(x, y, w, bh, col);
            }
        }

        // Bottom caption
        p.setPen(QColor("#6E7B96"));
        p.drawText(QRect(padLeft, padTop + gh + 2, gw, 14), Qt::AlignLeft | Qt::AlignVCenter,
                   QString("Frame Time History (%1 samples)").arg(samples.size()));
    }

private:
    ProfilerWidget* owner_ = nullptr;
};

ProfilerWidget::ProfilerWidget(QWidget* parent)
    : QWidget(parent) {
    ApplyTheme();
    samples_.reserve(kMaxSamples);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);

    // Top telemetry card row + buttons
    auto* top = new QHBoxLayout();
    top->setSpacing(8);

    auto makeStat = [&](const QString& title, QLabel*& outVal, const QString& color) {
        auto* card = new QWidget();
        card->setObjectName("StatCard");
        auto* vl = new QVBoxLayout(card);
        vl->setContentsMargins(8, 4, 8, 4);
        vl->setSpacing(0);
        auto* tLbl = new QLabel(title);
        tLbl->setStyleSheet("color:#7D8AA3; font-size:10px; font-weight:600;");
        outVal = new QLabel("-");
        outVal->setStyleSheet(QString("color:%1; font-size:13px; font-weight:700; font-family:'Consolas',monospace;").arg(color));
        vl->addWidget(tLbl);
        vl->addWidget(outVal);
        top->addWidget(card);
    };

    makeStat("FPS", fpsLbl_, "#4BD393");
    makeStat("FRAME MS", frameMsLbl_, "#E4EBF7");
    makeStat("1% LOW", low1Lbl_, "#E8B84E");
    makeStat("PEAK MS", peakMsLbl_, "#E36B6B");
    makeStat("DRAWS", drawsLbl_, "#7AB0FF");
    makeStat("TRIANGLES", trisLbl_, "#A6B6D4");
    makeStat("VIS / CULL", cullLbl_, "#84D2C5");
    makeStat("BODIES / FX", physLbl_, "#C39DF2");
    makeStat("RAM", ramLbl_, "#E4EBF7");

    top->addStretch(1);
    pauseBtn_ = new QPushButton("Pause");
    resetBtn_ = new QPushButton("Reset Peaks");
    top->addWidget(pauseBtn_);
    top->addWidget(resetBtn_);
    root->addLayout(top);

    graph_ = new ProfilerGraphWidget(this);
    root->addWidget(graph_, 1);

    connect(pauseBtn_, &QPushButton::clicked, this, [this]() {
        paused_ = !paused_;
        pauseBtn_->setText(paused_ ? "Resume" : "Pause");
    });
    connect(resetBtn_, &QPushButton::clicked, this, &ProfilerWidget::ResetPeaks);
}

void ProfilerWidget::ApplyTheme() {
    setStyleSheet(
        "QWidget { background:#11151E; color:#DCE2EE; font-family:'Inter','Segoe UI'; font-size:12px; }"
        "QWidget#StatCard { background:#161C29; border:1px solid #222B3F; border-radius:6px; }"
        "QPushButton { background:#1C2332; color:#DCE2EE; border:none; border-radius:5px; padding:4px 10px; font-weight:600; }"
        "QPushButton:hover { background:#273147; }");
}

void ProfilerWidget::ResetPeaks() {
    peakFrameMs_ = 0.0f;
    minFps_ = 0.0f;
    samples_.clear();
    if (graph_) graph_->update();
}

void ProfilerWidget::PushSample(const ProfilerSample& sample) {
    if (paused_) return;
    if (samples_.size() >= kMaxSamples) {
        samples_.erase(samples_.begin());
    }
    samples_.push_back(sample);
    if (sample.frameMs > peakFrameMs_) peakFrameMs_ = sample.frameMs;
    if (sample.fps > 0.1f && (minFps_ <= 0.0f || sample.fps < minFps_)) minFps_ = sample.fps;
    UpdateLabels(sample);
    if (graph_) graph_->update();
}

void ProfilerWidget::UpdateLabels(const ProfilerSample& s) {
    fpsLbl_->setText(QString::number(s.fps, 'f', 1));
    frameMsLbl_->setText(QString("%1 ms").arg(s.frameMs, 0, 'f', 2));
    peakMsLbl_->setText(QString("%1 ms").arg(peakFrameMs_, 0, 'f', 2));
    drawsLbl_->setText(QString::number(s.draws));
    trisLbl_->setText(s.tris >= 1000 ? QString("%1k").arg(s.tris / 1000.0, 0, 'f', 1) : QString::number(s.tris));
    cullLbl_->setText(QString("%1 / %2").arg(s.visibleEntities).arg(s.culledEntities));
    physLbl_->setText(QString("%1 / %2").arg(s.physicsBodies).arg(s.particles));
    ramLbl_->setText(QString("%1 MB").arg(s.ramMB, 0, 'f', 0));

    // Compute 1% low FPS from slowest frames in ring buffer
    if (samples_.size() >= 5) {
        std::vector<float> ms;
        ms.reserve(samples_.size());
        for (const auto& x : samples_) {
            if (x.frameMs > 0.01f) ms.push_back(x.frameMs);
        }
        if (!ms.empty()) {
            std::sort(ms.begin(), ms.end(), std::greater<float>());
            const size_t n = std::max<size_t>(1, ms.size() / 20);
            float sum = 0.0f;
            for (size_t i = 0; i < n; ++i) sum += ms[i];
            const float avgWorst = sum / static_cast<float>(n);
            low1Lbl_->setText(QString::number(avgWorst > 0.01f ? (1000.0f / avgWorst) : 0.0f, 'f', 1));
        }
    } else {
        low1Lbl_->setText(QString::number(s.fps, 'f', 1));
    }
}

double ProfilerWidget::QueryProcessRamMB() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
#endif
    return 0.0;
}

} // namespace Pi
