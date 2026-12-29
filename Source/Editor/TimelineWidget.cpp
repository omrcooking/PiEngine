#include "Editor/TimelineWidget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Pi {

class TimelineCanvas : public QWidget {
public:
    explicit TimelineCanvas(TimelineWidget* owner)
        : QWidget(owner), owner_(owner) {
        setMinimumHeight(140);
        setMouseTracking(true);
    }

protected:
    static constexpr int kLabelW = 148;
    static constexpr int kRulerH = 26;
    static constexpr int kRowH = 24;

    float TimeToX(float t) const {
        const float dur = std::max(0.1f, owner_->clip_.duration);
        const float avail = std::max(40.0f, static_cast<float>(width() - kLabelW - 20));
        return static_cast<float>(kLabelW) + (t / dur) * avail;
    }

    float XToTime(float x) const {
        const float dur = std::max(0.1f, owner_->clip_.duration);
        const float avail = std::max(40.0f, static_cast<float>(width() - kLabelW - 20));
        return std::clamp(((x - static_cast<float>(kLabelW)) / avail) * dur, 0.0f, dur);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const int W = width();
        const int H = height();
        p.fillRect(rect(), QColor("#121620"));

        // Left track label column
        p.fillRect(0, 0, kLabelW, H, QColor("#161B27"));
        p.setPen(QColor("#242D42"));
        p.drawLine(kLabelW, 0, kLabelW, H);

        // Ruler background
        p.fillRect(kLabelW, 0, W - kLabelW, kRulerH, QColor("#181E2B"));
        p.setPen(QColor("#263046"));
        p.drawLine(0, kRulerH, W, kRulerH);

        QFont smallFont = p.font();
        smallFont.setPixelSize(11);
        p.setFont(smallFont);
        p.setPen(QColor("#8C99B3"));
        p.drawText(QRect(10, 0, kLabelW - 14, kRulerH), Qt::AlignVCenter | Qt::AlignLeft, "Track");

        // Ruler ticks
        const float dur = std::max(0.1f, owner_->clip_.duration);
        const float step = (dur <= 2.5f) ? 0.25f : (dur <= 6.0f ? 0.5f : 1.0f);
        for (float t = 0.0f; t <= dur + 0.001f; t += step) {
            const int x = static_cast<int>(std::round(TimeToX(t)));
            const bool major = std::fabs(std::fmod(t, 1.0f)) < 0.02f || std::fabs(std::fmod(t, 1.0f) - 1.0f) < 0.02f;
            p.setPen(major ? QColor("#4A5875") : QColor("#293349"));
            p.drawLine(x, major ? 8 : 16, x, kRulerH);
            p.setPen(QColor("#20283A"));
            p.drawLine(x, kRulerH, x, H);
            if (major) {
                p.setPen(QColor("#9BA8C2"));
                p.drawText(x + 3, 14, QString("%1s").arg(t, 0, 'f', 1));
            }
        }

        // Track rows & diamond keyframes
        const auto& tracks = owner_->clip_.tracks;
        for (int ti = 0; ti < static_cast<int>(tracks.size()); ++ti) {
            const int y0 = kRulerH + ti * kRowH;
            if (y0 > H) break;
            const int cy = y0 + kRowH / 2;

            p.fillRect(kLabelW + 1, y0, W - kLabelW, kRowH, (ti % 2 == 0) ? QColor("#141923") : QColor("#11151E"));
            p.setPen(QColor("#1F2738"));
            p.drawLine(0, y0 + kRowH, W, y0 + kRowH);

            if (ti == owner_->selectedTrackIdx_) {
                p.fillRect(0, y0, kLabelW, kRowH, QColor("#223453"));
            }
            p.setPen(ti == owner_->selectedTrackIdx_ ? QColor("#FFFFFF") : QColor("#C6D0E3"));
            p.drawText(QRect(10, y0, kLabelW - 14, kRowH), Qt::AlignVCenter | Qt::AlignLeft,
                       QString::fromLatin1(AnimPropertyName(tracks[ti].property)));

            const auto& keys = tracks[ti].keys;
            if (keys.size() >= 2) {
                const float xa = TimeToX(keys.front().time);
                const float xb = TimeToX(keys.back().time);
                p.setPen(QPen(QColor("#2C4875"), 2.0));
                p.drawLine(QPointF(xa, cy), QPointF(xb, cy));
            }

            for (int ki = 0; ki < static_cast<int>(keys.size()); ++ki) {
                const float kx = TimeToX(keys[ki].time);
                const bool sel = (ti == owner_->selectedTrackIdx_ && ki == owner_->selectedKeyIdx_);
                QPolygonF diamond;
                const float r = sel ? 6.5f : 5.2f;
                diamond << QPointF(kx, cy - r)
                        << QPointF(kx + r, cy)
                        << QPointF(kx, cy + r)
                        << QPointF(kx - r, cy);
                QColor fill("#3975D6");
                if (keys[ki].interp == AnimInterp::EaseInOut) fill = QColor("#3BA892");
                else if (keys[ki].interp == AnimInterp::Step) fill = QColor("#D9822B");
                if (sel) fill = QColor("#FFCA42");
                p.setPen(QPen(sel ? QColor("#FFFFFF") : QColor("#0E131C"), 1.3));
                p.setBrush(fill);
                p.drawPolygon(diamond);
            }
        }

        // Hint when no tracks exist
        if (tracks.empty()) {
            p.setPen(QColor("#6E7B96"));
            p.drawText(QRect(kLabelW + 12, kRulerH + 10, W - kLabelW - 24, 40),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       "Click 'New' or '+ Key' to create keyframe tracks for the selected entity.");
        }

        // Playhead
        const float px = TimeToX(owner_->currentTime_);
        p.setPen(QPen(QColor("#E35B5B"), 1.8));
        p.drawLine(QPointF(px, 0), QPointF(px, H));
        QPolygonF head;
        head << QPointF(px - 6, 0) << QPointF(px + 6, 0) << QPointF(px + 6, 10) << QPointF(px, 16) << QPointF(px - 6, 10);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#E35B5B"));
        p.drawPolygon(head);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        const QPointF pos = e->position();

        // Hit-test keyframe diamonds first
        const auto& tracks = owner_->clip_.tracks;
        for (int ti = 0; ti < static_cast<int>(tracks.size()); ++ti) {
            const float cy = static_cast<float>(kRulerH + ti * kRowH + kRowH / 2);
            if (std::fabs(pos.y() - cy) > 9.0f) continue;
            for (int ki = 0; ki < static_cast<int>(tracks[ti].keys.size()); ++ki) {
                const float kx = TimeToX(tracks[ti].keys[ki].time);
                if (std::fabs(pos.x() - kx) <= 8.0f) {
                    owner_->selectedTrackIdx_ = ti;
                    owner_->selectedKeyIdx_ = ki;
                    owner_->interpCombo_->blockSignals(true);
                    owner_->interpCombo_->setCurrentIndex(static_cast<int>(tracks[ti].keys[ki].interp));
                    owner_->interpCombo_->blockSignals(false);
                    owner_->currentTime_ = tracks[ti].keys[ki].time;
                    owner_->ApplyCurrentTimeToEntity();
                    owner_->UpdateHeaderLabels();
                    draggingKey_ = true;
                    update();
                    return;
                }
            }
        }

        // Scrub playhead if clicking ruler or empty track area
        if (pos.x() >= kLabelW) {
            draggingPlayhead_ = true;
            owner_->currentTime_ = XToTime(static_cast<float>(pos.x()));
            owner_->ApplyCurrentTimeToEntity();
            owner_->UpdateHeaderLabels();
            update();
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const float t = XToTime(static_cast<float>(e->position().x()));
        if (draggingKey_) {
            auto& tracks = owner_->clip_.tracks;
            if (owner_->selectedTrackIdx_ >= 0 && owner_->selectedTrackIdx_ < static_cast<int>(tracks.size())) {
                auto& keys = tracks[owner_->selectedTrackIdx_].keys;
                if (owner_->selectedKeyIdx_ >= 0 && owner_->selectedKeyIdx_ < static_cast<int>(keys.size())) {
                    keys[owner_->selectedKeyIdx_].time = t;
                    const float targetVal = keys[owner_->selectedKeyIdx_].value;
                    tracks[owner_->selectedTrackIdx_].SortKeys();
                    for (int i = 0; i < static_cast<int>(keys.size()); ++i) {
                        if (std::fabs(keys[i].time - t) < 0.0005f && std::fabs(keys[i].value - targetVal) < 0.0005f) {
                            owner_->selectedKeyIdx_ = i;
                            break;
                        }
                    }
                    owner_->currentTime_ = t;
                    owner_->ApplyCurrentTimeToEntity();
                    owner_->UpdateHeaderLabels();
                    update();
                }
            }
        } else if (draggingPlayhead_) {
            owner_->currentTime_ = t;
            owner_->ApplyCurrentTimeToEntity();
            owner_->UpdateHeaderLabels();
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent*) override {
        draggingKey_ = false;
        draggingPlayhead_ = false;
    }

private:
    TimelineWidget* owner_ = nullptr;
    bool draggingPlayhead_ = false;
    bool draggingKey_ = false;
};

TimelineWidget::TimelineWidget(QWidget* parent)
    : QWidget(parent) {
    ApplyTheme();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 5, 6, 6);
    root->setSpacing(5);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);

    entityLabel_ = new QLabel("No Entity");
    entityLabel_->setStyleSheet("font-weight:700; color:#E8EEF9; padding:0 6px;");
    clipLabel_ = new QLabel("Unsaved Clip");
    clipLabel_->setStyleSheet("color:#8EA0BF; padding:0 4px;");

    newBtn_ = new QPushButton("New");
    loadBtn_ = new QPushButton("Load");
    saveBtn_ = new QPushButton("Save");
    playBtn_ = new QPushButton("Play");
    playBtn_->setObjectName("AccentBtn");

    loopCheck_ = new QCheckBox("Loop");
    loopCheck_->setChecked(true);

    durationSpin_ = new QDoubleSpinBox();
    durationSpin_->setRange(0.2, 120.0);
    durationSpin_->setSingleStep(0.5);
    durationSpin_->setSuffix(" s");
    durationSpin_->setValue(2.0);
    durationSpin_->setFixedWidth(74);

    timeLabel_ = new QLabel("0.00 / 2.00s");
    timeLabel_->setStyleSheet("color:#9BB0D4; font-family:'Consolas',monospace; padding:0 6px;");

    addKeyBtn_ = new QPushButton("+ Keyframe");
    delKeyBtn_ = new QPushButton("Del Key");

    interpCombo_ = new QComboBox();
    interpCombo_->addItems({"Linear", "EaseInOut", "Step"});
    interpCombo_->setFixedWidth(96);

    bar->addWidget(entityLabel_);
    bar->addWidget(clipLabel_);
    bar->addWidget(newBtn_);
    bar->addWidget(loadBtn_);
    bar->addWidget(saveBtn_);
    bar->addSpacing(8);
    bar->addWidget(playBtn_);
    bar->addWidget(loopCheck_);
    bar->addWidget(durationSpin_);
    bar->addWidget(timeLabel_);
    bar->addStretch(1);
    bar->addWidget(addKeyBtn_);
    bar->addWidget(delKeyBtn_);
    bar->addWidget(interpCombo_);
    root->addLayout(bar);

    canvas_ = new TimelineCanvas(this);
    root->addWidget(canvas_, 1);

    connect(newBtn_, &QPushButton::clicked, this, &TimelineWidget::OnNewClip);
    connect(loadBtn_, &QPushButton::clicked, this, &TimelineWidget::OnLoadClip);
    connect(saveBtn_, &QPushButton::clicked, this, &TimelineWidget::OnSaveClip);
    connect(playBtn_, &QPushButton::clicked, this, &TimelineWidget::OnTogglePlay);
    connect(loopCheck_, &QCheckBox::toggled, this, &TimelineWidget::OnLoopToggled);
    connect(durationSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &TimelineWidget::OnDurationChanged);
    connect(addKeyBtn_, &QPushButton::clicked, this, &TimelineWidget::OnAddKeyframeCurrent);
    connect(delKeyBtn_, &QPushButton::clicked, this, &TimelineWidget::OnDeleteSelectedKey);
    connect(interpCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &TimelineWidget::OnInterpChanged);

    previewTimer_.setInterval(16);
    connect(&previewTimer_, &QTimer::timeout, this, &TimelineWidget::OnPreviewTick);
}

void TimelineWidget::ApplyTheme() {
    setStyleSheet(
        "QWidget { background:#11151E; color:#DCE2EE; font-family:'Inter','Segoe UI'; font-size:12px; }"
        "QPushButton { background:#1C2332; color:#DCE2EE; border:none; border-radius:5px; padding:4px 10px; font-weight:600; }"
        "QPushButton:hover { background:#273147; }"
        "QPushButton#AccentBtn { background:#3975D6; color:#FFFFFF; }"
        "QPushButton#AccentBtn:hover { background:#4985E6; }"
        "QComboBox, QDoubleSpinBox { background:#161B27; color:#E4E9F4; border:1px solid #242D42; border-radius:5px; padding:2px 6px; }");
}

void TimelineWidget::SetSceneContext(Scene* scene, uint32_t selectedEntityId) {
    scene_ = scene;
    selectedEntityId_ = selectedEntityId;
    UpdateHeaderLabels();
    canvas_->update();
}

void TimelineWidget::SetProjectDirectory(const std::string& projectDir) {
    projectDir_ = projectDir;
}

bool TimelineWidget::LoadClipFile(const std::string& filePath) {
    AnimationClip loaded;
    std::string err;
    if (!loaded.LoadFromFileOrPak(filePath, err)) {
        QMessageBox::warning(this, "Load Animation", QString::fromStdString(err));
        return false;
    }
    clip_ = std::move(loaded);
    currentClipPath_ = filePath;
    currentTime_ = 0.0f;
    selectedTrackIdx_ = clip_.tracks.empty() ? -1 : 0;
    selectedKeyIdx_ = -1;
    durationSpin_->blockSignals(true);
    durationSpin_->setValue(clip_.duration);
    durationSpin_->blockSignals(false);
    loopCheck_->blockSignals(true);
    loopCheck_->setChecked(clip_.loop);
    loopCheck_->blockSignals(false);
    UpdateHeaderLabels();
    canvas_->update();
    return true;
}

void TimelineWidget::StopPreview() {
    previewPlaying_ = false;
    previewTimer_.stop();
    playBtn_->setText("Play");
}

void TimelineWidget::UpdateHeaderLabels() {
    if (scene_ && selectedEntityId_ != 0) {
        if (const Entity* e = scene_->FindEntity(selectedEntityId_)) {
            entityLabel_->setText(QString::fromStdString(e->name));
        } else {
            entityLabel_->setText("No Entity");
        }
    } else {
        entityLabel_->setText("No Entity");
    }

    if (!currentClipPath_.empty()) {
        clipLabel_->setText(QFileInfo(QString::fromStdString(currentClipPath_)).fileName());
    } else {
        clipLabel_->setText(QString::fromStdString(clip_.name));
    }

    timeLabel_->setText(QString("%1 / %2s").arg(currentTime_, 0, 'f', 2).arg(clip_.duration, 0, 'f', 2));
}

void TimelineWidget::ApplyCurrentTimeToEntity() {
    if (!scene_ || selectedEntityId_ == 0) return;
    if (Entity* e = scene_->FindEntity(selectedEntityId_)) {
        clip_.ApplyToEntity(*e, currentTime_);
        emit sceneModified();
    }
}

void TimelineWidget::OnNewClip() {
    if (scene_ && selectedEntityId_ != 0) {
        if (const Entity* e = scene_->FindEntity(selectedEntityId_)) {
            clip_ = AnimationClip::CreateStarterClip(*e, e->name + "_Anim");
        }
    } else {
        clip_ = AnimationClip{};
    }
    currentClipPath_.clear();
    currentTime_ = 0.0f;
    selectedTrackIdx_ = clip_.tracks.empty() ? -1 : 0;
    selectedKeyIdx_ = -1;
    durationSpin_->blockSignals(true);
    durationSpin_->setValue(clip_.duration);
    durationSpin_->blockSignals(false);
    loopCheck_->blockSignals(true);
    loopCheck_->setChecked(clip_.loop);
    loopCheck_->blockSignals(false);
    UpdateHeaderLabels();
    canvas_->update();
}

void TimelineWidget::OnLoadClip() {
    const QString startDir = projectDir_.empty()
        ? QDir::currentPath()
        : QDir(QString::fromStdString(projectDir_)).filePath("Animations");
    QDir().mkpath(startDir);
    const QString path = QFileDialog::getOpenFileName(this, "Open Animation Clip", startDir, "Pi Animation (*.pianim)");
    if (!path.isEmpty()) {
        LoadClipFile(QDir::cleanPath(path).toStdString());
    }
}

void TimelineWidget::OnSaveClip() {
    QString path = QString::fromStdString(currentClipPath_);
    if (path.isEmpty()) {
        const QString startDir = projectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(projectDir_)).filePath("Animations");
        QDir().mkpath(startDir);
        path = QFileDialog::getSaveFileName(this, "Save Animation Clip",
                                            QDir(startDir).filePath("NewAnim.pianim"),
                                            "Pi Animation (*.pianim)");
        if (path.isEmpty()) return;
        if (!path.endsWith(".pianim", Qt::CaseInsensitive)) path += ".pianim";
    }
    std::string err;
    if (!clip_.SaveToFile(path.toStdString(), err)) {
        QMessageBox::warning(this, "Save Animation", QString::fromStdString(err));
        return;
    }
    currentClipPath_ = QDir::cleanPath(path).toStdString();
    UpdateHeaderLabels();
    if (scene_ && selectedEntityId_ != 0) {
        if (Entity* e = scene_->FindEntity(selectedEntityId_)) {
            e->animation.enabled = true;
            e->animation.clipPath = currentClipPath_;
            e->animation.loop = clip_.loop;
            emit clipAssignedToEntity(selectedEntityId_, QString::fromStdString(currentClipPath_));
        }
    }
}

void TimelineWidget::OnTogglePlay() {
    previewPlaying_ = !previewPlaying_;
    if (previewPlaying_) {
        playBtn_->setText("Stop");
        previewTimer_.start();
    } else {
        playBtn_->setText("Play");
        previewTimer_.stop();
    }
}

void TimelineWidget::OnLoopToggled(bool checked) {
    clip_.loop = checked;
}

void TimelineWidget::OnDurationChanged(double val) {
    clip_.duration = std::max(0.2f, static_cast<float>(val));
    if (currentTime_ > clip_.duration) currentTime_ = clip_.duration;
    UpdateHeaderLabels();
    canvas_->update();
}

void TimelineWidget::OnAddKeyframeCurrent() {
    if (!scene_ || selectedEntityId_ == 0) return;
    const Entity* e = scene_->FindEntity(selectedEntityId_);
    if (!e) return;
    const auto interp = static_cast<AnimInterp>(std::clamp(interpCombo_->currentIndex(), 0, 2));
    const AnimProperty props[] = {
        AnimProperty::PosX, AnimProperty::PosY, AnimProperty::PosZ,
        AnimProperty::RotX, AnimProperty::RotY, AnimProperty::RotZ,
        AnimProperty::ScaleX, AnimProperty::ScaleY, AnimProperty::ScaleZ
    };
    for (AnimProperty p : props) {
        clip_.EnsureTrack(p).SetOrAddKey(currentTime_, GetEntityAnimProperty(*e, p), interp);
    }
    if (selectedTrackIdx_ < 0) selectedTrackIdx_ = 0;
    UpdateHeaderLabels();
    canvas_->update();
}

void TimelineWidget::OnDeleteSelectedKey() {
    if (selectedTrackIdx_ < 0 || selectedTrackIdx_ >= static_cast<int>(clip_.tracks.size())) return;
    AnimTrack& tr = clip_.tracks[selectedTrackIdx_];
    if (selectedKeyIdx_ >= 0 && selectedKeyIdx_ < static_cast<int>(tr.keys.size())) {
        tr.RemoveKeyAtIndex(static_cast<size_t>(selectedKeyIdx_));
        selectedKeyIdx_ = -1;
        canvas_->update();
    }
}

void TimelineWidget::OnInterpChanged(int index) {
    if (selectedTrackIdx_ < 0 || selectedTrackIdx_ >= static_cast<int>(clip_.tracks.size())) return;
    AnimTrack& tr = clip_.tracks[selectedTrackIdx_];
    if (selectedKeyIdx_ >= 0 && selectedKeyIdx_ < static_cast<int>(tr.keys.size())) {
        tr.keys[selectedKeyIdx_].interp = static_cast<AnimInterp>(std::clamp(index, 0, 2));
        canvas_->update();
    }
}

void TimelineWidget::OnPreviewTick() {
    if (!previewPlaying_) return;
    currentTime_ += 0.016f;
    if (currentTime_ > clip_.duration) {
        if (clip_.loop) {
            currentTime_ = std::fmod(currentTime_, clip_.duration);
        } else {
            currentTime_ = clip_.duration;
            StopPreview();
        }
    }
    ApplyCurrentTimeToEntity();
    UpdateHeaderLabels();
    canvas_->update();
}

} // namespace Pi
