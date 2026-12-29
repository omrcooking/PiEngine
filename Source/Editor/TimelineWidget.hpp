#pragma once

#include "Core/Animator.hpp"
#include "Core/Scene.hpp"

#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <string>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;

namespace Pi {

class TimelineCanvas;

class TimelineWidget : public QWidget {
    Q_OBJECT

public:
    explicit TimelineWidget(QWidget* parent = nullptr);

    void SetSceneContext(Scene* scene, uint32_t selectedEntityId);
    void SetProjectDirectory(const std::string& projectDir);
    bool LoadClipFile(const std::string& filePath);
    const std::string& CurrentClipPath() const { return currentClipPath_; }
    void StopPreview();

signals:
    void sceneModified();
    void clipAssignedToEntity(uint32_t entityId, const QString& clipPath);

private slots:
    void OnNewClip();
    void OnLoadClip();
    void OnSaveClip();
    void OnTogglePlay();
    void OnLoopToggled(bool checked);
    void OnDurationChanged(double val);
    void OnAddKeyframeCurrent();
    void OnDeleteSelectedKey();
    void OnInterpChanged(int index);
    void OnPreviewTick();

private:
    void ApplyTheme();
    void UpdateHeaderLabels();
    void ApplyCurrentTimeToEntity();

    Scene* scene_ = nullptr;
    uint32_t selectedEntityId_ = 0;
    std::string projectDir_;
    std::string currentClipPath_;
    AnimationClip clip_;

    float currentTime_ = 0.0f;
    bool previewPlaying_ = false;
    int selectedTrackIdx_ = -1;
    int selectedKeyIdx_ = -1;
    QTimer previewTimer_;

    QLabel* entityLabel_ = nullptr;
    QLabel* clipLabel_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QPushButton* newBtn_ = nullptr;
    QPushButton* loadBtn_ = nullptr;
    QPushButton* saveBtn_ = nullptr;
    QPushButton* playBtn_ = nullptr;
    QCheckBox* loopCheck_ = nullptr;
    QDoubleSpinBox* durationSpin_ = nullptr;
    QPushButton* addKeyBtn_ = nullptr;
    QPushButton* delKeyBtn_ = nullptr;
    QComboBox* interpCombo_ = nullptr;
    TimelineCanvas* canvas_ = nullptr;

    friend class TimelineCanvas;
};

} // namespace Pi
