#pragma once

#include "Core/AudioEngine.hpp"
#include "Core/Scene.hpp"

#include <QWidget>

#include <cstdint>

class QLabel;
class QPushButton;
class QSlider;
class QVBoxLayout;

namespace Pi {

class AudioMeterBar : public QWidget {
    Q_OBJECT
public:
    explicit AudioMeterBar(QWidget* parent = nullptr);
    void SetLevel(float level01);
protected:
    void paintEvent(QPaintEvent* event) override;
private:
    float level_ = 0.0f;
};

class AudioMixerWidget : public QWidget {
    Q_OBJECT

public:
    explicit AudioMixerWidget(QWidget* parent = nullptr);

    void RefreshFromScene(const Scene& scene, const AudioDeviceInfo& devInfo, float masterVolume, bool isPlaying);

signals:
    void MasterVolumeChanged(float volume);
    void BusVolumeChanged(AudioBus bus, float volume);
    void ReverbMixChanged(float mix01);
    void LowPassChanged(float cutoffHz);
    void TestToneRequested();
    void StopAllRequested();
    void PlayEntityRequested(uint32_t entityId);
    void StopEntityRequested(uint32_t entityId);
    void EntityAudioChanged(uint32_t entityId, float volume, bool loop, bool spatial);

private:
    QLabel* deviceLabel_ = nullptr;
    QSlider* masterSlider_ = nullptr;
    QLabel* masterValLabel_ = nullptr;
    QSlider* musicSlider_ = nullptr;
    QSlider* sfxSlider_ = nullptr;
    QSlider* ambientSlider_ = nullptr;
    QSlider* reverbSlider_ = nullptr;
    QLabel* reverbValLabel_ = nullptr;
    QSlider* lpfSlider_ = nullptr;
    QLabel* lpfValLabel_ = nullptr;
    QPushButton* muteBtn_ = nullptr;
    AudioMeterBar* meterBar_ = nullptr;
    QVBoxLayout* channelsLayout_ = nullptr;
    float preMuteVolume_ = 1.0f;
    bool muted_ = false;
    bool updating_ = false;
};

} // namespace Pi
