#pragma once

#include <QWidget>

#include <cstdint>
#include <vector>

class QLabel;
class QPushButton;

namespace Pi {

struct ProfilerSample {
    float fps = 0.0f;
    float frameMs = 0.0f;
    uint32_t draws = 0;
    uint32_t tris = 0;
    uint32_t visibleEntities = 0;
    uint32_t culledEntities = 0;
    uint32_t physicsBodies = 0;
    uint32_t particles = 0;
    double ramMB = 0.0;
};

class ProfilerGraphWidget;

class ProfilerWidget : public QWidget {
    Q_OBJECT

public:
    explicit ProfilerWidget(QWidget* parent = nullptr);

    void PushSample(const ProfilerSample& sample);
    void ResetPeaks();

    static double QueryProcessRamMB();

private:
    void ApplyTheme();
    void UpdateLabels(const ProfilerSample& s);

    static constexpr size_t kMaxSamples = 180;
    std::vector<ProfilerSample> samples_;
    bool paused_ = false;
    float peakFrameMs_ = 0.0f;
    float minFps_ = 0.0f;

    QPushButton* pauseBtn_ = nullptr;
    QPushButton* resetBtn_ = nullptr;
    QLabel* fpsLbl_ = nullptr;
    QLabel* frameMsLbl_ = nullptr;
    QLabel* low1Lbl_ = nullptr;
    QLabel* peakMsLbl_ = nullptr;
    QLabel* drawsLbl_ = nullptr;
    QLabel* trisLbl_ = nullptr;
    QLabel* cullLbl_ = nullptr;
    QLabel* physLbl_ = nullptr;
    QLabel* ramLbl_ = nullptr;
    ProfilerGraphWidget* graph_ = nullptr;

    friend class ProfilerGraphWidget;
};

} // namespace Pi
