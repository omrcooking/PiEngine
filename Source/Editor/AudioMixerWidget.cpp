#include "Editor/AudioMixerWidget.hpp"

#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>

namespace Pi {

AudioMeterBar::AudioMeterBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(8);
    setMinimumWidth(80);
}

void AudioMeterBar::SetLevel(float level01) {
    level_ = std::clamp(level01, 0.0f, 1.0f);
    update();
}

void AudioMeterBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x0b, 0x0f, 0x17));
    const int fillW = static_cast<int>(width() * level_);
    if (fillW > 0) {
        QLinearGradient grad(0, 0, width(), 0);
        grad.setColorAt(0.0, QColor(0x22, 0xc5, 0x5e));
        grad.setColorAt(0.7, QColor(0xea, 0xb3, 0x08));
        grad.setColorAt(1.0, QColor(0xef, 0x44, 0x44));
        p.fillRect(0, 0, fillW, height(), grad);
    }
}

AudioMixerWidget::AudioMixerWidget(QWidget* parent) : QWidget(parent) {
    setStyleSheet(
        "QWidget { background:#0f131b; color:#e5e7eb; }"
        "QLabel { color:#cbd5e1; }"
        "QPushButton { background:#1d2534; color:#e5e7eb; border:none; border-radius:3px; padding:3px 9px; }"
        "QPushButton:hover { background:#2a354b; }"
        "QPushButton:checked { background:#b91c1c; color:#ffffff; }"
        "QCheckBox { color:#cbd5e1; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);

    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);

    deviceLabel_ = new QLabel("miniaudio");
    deviceLabel_->setStyleSheet("color:#94a3b8; font-weight:600;");
    topBar->addWidget(deviceLabel_);
    topBar->addSpacing(8);

    topBar->addWidget(new QLabel("Master"));
    masterSlider_ = new QSlider(Qt::Horizontal);
    masterSlider_->setRange(0, 100);
    masterSlider_->setValue(100);
    masterSlider_->setMaximumWidth(150);
    topBar->addWidget(masterSlider_);

    masterValLabel_ = new QLabel("100%");
    masterValLabel_->setMinimumWidth(36);
    topBar->addWidget(masterValLabel_);

    muteBtn_ = new QPushButton("Mute");
    muteBtn_->setCheckable(true);
    topBar->addWidget(muteBtn_);

    meterBar_ = new AudioMeterBar();
    topBar->addWidget(meterBar_, 1);

    auto* testBtn = new QPushButton("Test 440Hz");
    auto* stopAllBtn = new QPushButton("Stop All");
    topBar->addWidget(testBtn);
    topBar->addWidget(stopAllBtn);
    root->addLayout(topBar);

    auto* dspBar = new QHBoxLayout();
    dspBar->setSpacing(8);
    auto makeBusSlider = [&](const char* label, int initVal, QSlider** outSlider, auto onChange) {
        dspBar->addWidget(new QLabel(label));
        auto* sl = new QSlider(Qt::Horizontal);
        sl->setRange(0, 100);
        sl->setValue(initVal);
        sl->setMaximumWidth(86);
        dspBar->addWidget(sl);
        *outSlider = sl;
        connect(sl, &QSlider::valueChanged, this, onChange);
    };
    makeBusSlider("Music", 85, &musicSlider_, [this](int v) {
        if (!updating_) emit BusVolumeChanged(AudioBus::Music, static_cast<float>(v) / 100.0f);
    });
    makeBusSlider("SFX", 100, &sfxSlider_, [this](int v) {
        if (!updating_) emit BusVolumeChanged(AudioBus::SFX, static_cast<float>(v) / 100.0f);
    });
    makeBusSlider("Ambient", 75, &ambientSlider_, [this](int v) {
        if (!updating_) emit BusVolumeChanged(AudioBus::Ambient, static_cast<float>(v) / 100.0f);
    });

    dspBar->addSpacing(8);
    dspBar->addWidget(new QLabel("Reverb"));
    reverbSlider_ = new QSlider(Qt::Horizontal);
    reverbSlider_->setRange(0, 100);
    reverbSlider_->setValue(0);
    reverbSlider_->setMaximumWidth(86);
    reverbValLabel_ = new QLabel("0%");
    reverbValLabel_->setMinimumWidth(30);
    dspBar->addWidget(reverbSlider_);
    dspBar->addWidget(reverbValLabel_);
    connect(reverbSlider_, &QSlider::valueChanged, this, [this](int v) {
        reverbValLabel_->setText(QString("%1%").arg(v));
        if (!updating_) emit ReverbMixChanged(static_cast<float>(v) / 100.0f);
    });

    dspBar->addWidget(new QLabel("LPF"));
    lpfSlider_ = new QSlider(Qt::Horizontal);
    lpfSlider_->setRange(200, 20000);
    lpfSlider_->setValue(20000);
    lpfSlider_->setMaximumWidth(96);
    lpfValLabel_ = new QLabel("20k Hz");
    lpfValLabel_->setMinimumWidth(46);
    dspBar->addWidget(lpfSlider_);
    dspBar->addWidget(lpfValLabel_);
    connect(lpfSlider_, &QSlider::valueChanged, this, [this](int hz) {
        lpfValLabel_->setText(hz >= 1000 ? QString("%1k Hz").arg(hz / 1000.0, 0, 'f', 1) : QString("%1 Hz").arg(hz));
        if (!updating_) emit LowPassChanged(static_cast<float>(hz));
    });
    dspBar->addStretch(1);
    root->addLayout(dspBar);

    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* container = new QWidget();
    channelsLayout_ = new QVBoxLayout(container);
    channelsLayout_->setContentsMargins(0, 2, 0, 2);
    channelsLayout_->setSpacing(4);
    channelsLayout_->addStretch(1);
    scroll->setWidget(container);
    root->addWidget(scroll, 1);

    connect(masterSlider_, &QSlider::valueChanged, this, [this](int val) {
        if (updating_) return;
        masterValLabel_->setText(QString("%1%").arg(val));
        const float vol = static_cast<float>(val) / 100.0f;
        if (val > 0 && muted_) {
            muted_ = false;
            muteBtn_->setChecked(false);
        }
        meterBar_->SetLevel(vol * 0.4f);
        emit MasterVolumeChanged(vol);
    });

    connect(muteBtn_, &QPushButton::toggled, this, [this](bool on) {
        if (updating_) return;
        muted_ = on;
        updating_ = true;
        if (on) {
            preMuteVolume_ = static_cast<float>(masterSlider_->value()) / 100.0f;
            masterSlider_->setValue(0);
            masterValLabel_->setText("0%");
            meterBar_->SetLevel(0.0f);
            emit MasterVolumeChanged(0.0f);
        } else {
            const int pct = std::clamp(static_cast<int>(preMuteVolume_ * 100.0f + 0.5f), 0, 100);
            masterSlider_->setValue(pct);
            masterValLabel_->setText(QString("%1%").arg(pct));
            meterBar_->SetLevel(preMuteVolume_ * 0.4f);
            emit MasterVolumeChanged(preMuteVolume_);
        }
        updating_ = false;
    });

    connect(testBtn, &QPushButton::clicked, this, &AudioMixerWidget::TestToneRequested);
    connect(stopAllBtn, &QPushButton::clicked, this, &AudioMixerWidget::StopAllRequested);
}

void AudioMixerWidget::RefreshFromScene(const Scene& scene, const AudioDeviceInfo& devInfo, float masterVolume, bool isPlaying) {
    updating_ = true;
    const QString devText = devInfo.name.empty()
        ? QString("miniaudio (offline)")
        : QString("%1 • %2 Hz • %3 ch").arg(QString::fromStdString(devInfo.name)).arg(devInfo.sampleRate).arg(devInfo.channels);
    deviceLabel_->setText(devText);
    const int pct = std::clamp(static_cast<int>(masterVolume * 100.0f + 0.5f), 0, 100);
    masterSlider_->setValue(pct);
    masterValLabel_->setText(QString("%1%").arg(pct));
    updating_ = false;

    while (QLayoutItem* item = channelsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    int count = 0;
    float estLevel = 0.0f;
    for (const Entity& e : scene.Entities()) {
        if (!e.audio.enabled) continue;
        ++count;
        if (isPlaying && e.audio.playOnStart) {
            estLevel = std::max(estLevel, e.audio.volume * masterVolume * 0.72f);
        }

        auto* rowWidget = new QWidget();
        rowWidget->setStyleSheet("background:#151b26; border-radius:4px;");
        auto* row = new QHBoxLayout(rowWidget);
        row->setContentsMargins(8, 4, 8, 4);
        row->setSpacing(8);

        auto* nameLbl = new QLabel(QString::fromStdString(e.name));
        nameLbl->setStyleSheet("font-weight:600; color:#f1f5f9;");
        nameLbl->setMinimumWidth(120);
        row->addWidget(nameLbl);

        const QString clipName = e.audio.clipPath.empty() ? QString("(no clip)") : QFileInfo(QString::fromStdString(e.audio.clipPath)).fileName();
        auto* clipLbl = new QLabel(clipName);
        clipLbl->setStyleSheet("color:#94a3b8;");
        clipLbl->setMinimumWidth(120);
        row->addWidget(clipLbl);

        auto* volSlider = new QSlider(Qt::Horizontal);
        volSlider->setRange(0, 200);
        volSlider->setValue(std::clamp(static_cast<int>(e.audio.volume * 100.0f + 0.5f), 0, 200));
        volSlider->setMaximumWidth(110);
        row->addWidget(volSlider);

        auto* volVal = new QLabel(QString("%1%").arg(volSlider->value()));
        volVal->setMinimumWidth(36);
        row->addWidget(volVal);

        auto* loopCheck = new QCheckBox("Loop");
        loopCheck->setChecked(e.audio.loop);
        row->addWidget(loopCheck);

        auto* spatialCheck = new QCheckBox("3D");
        spatialCheck->setChecked(e.audio.spatial);
        row->addWidget(spatialCheck);

        auto* distLbl = new QLabel(QString("%1–%2m").arg(e.audio.minDistance, 0, 'f', 1).arg(e.audio.maxDistance, 0, 'f', 1));
        distLbl->setStyleSheet("color:#64748b;");
        row->addWidget(distLbl);

        row->addStretch(1);

        auto* playBtn = new QPushButton("Play");
        auto* stopBtn = new QPushButton("Stop");
        row->addWidget(playBtn);
        row->addWidget(stopBtn);

        const uint32_t eid = e.id;
        auto emitChange = [this, eid, volSlider, volVal, loopCheck, spatialCheck]() {
            volVal->setText(QString("%1%").arg(volSlider->value()));
            emit EntityAudioChanged(eid, static_cast<float>(volSlider->value()) / 100.0f, loopCheck->isChecked(), spatialCheck->isChecked());
        };
        connect(volSlider, &QSlider::valueChanged, this, emitChange);
        connect(loopCheck, &QCheckBox::toggled, this, emitChange);
        connect(spatialCheck, &QCheckBox::toggled, this, emitChange);
        connect(playBtn, &QPushButton::clicked, this, [this, eid]() { emit PlayEntityRequested(eid); });
        connect(stopBtn, &QPushButton::clicked, this, [this, eid]() { emit StopEntityRequested(eid); });

        channelsLayout_->addWidget(rowWidget);
    }

    if (count == 0) {
        auto* info = new QLabel("No active AudioSource entities in scene. Add one via Entity -> Add Audio Source.");
        info->setStyleSheet("color:#64748b; padding:10px;");
        channelsLayout_->addWidget(info);
    }
    channelsLayout_->addStretch(1);
    meterBar_->SetLevel(estLevel);
}

} // namespace Pi
