#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <array>
#include <cstdint>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;

namespace Pi {

class DX12ViewportWindow;
struct Entity;
class Scene;

// Compact docked Film / Camera Rail widget hosted in MainWindow.
// Drives a real 3D Spline camera path editable directly inside the main DX12 viewport.
class MovieMakerWidget : public QWidget {
    Q_OBJECT

public:
    MovieMakerWidget(
        Scene* scene,
        DX12ViewportWindow* viewport,
        QWidget* parent = nullptr);
    ~MovieMakerWidget() override;

    void SetProjectDirectory(const QString& projectDir);
    void SetViewport(DX12ViewportWindow* viewport);
    void SyncFromScene();
    uint32_t CreateNewCameraRail();

signals:
    void entitySelectedRequested(uint32_t entityId);
    void sceneModified();
    void syncBusyChanged(bool active, const QString& label);

private slots:
    void OnNewCameraRail();
    void OnRailSelected(int idx);
    void OnAddPointAtCamera();
    void OnDeleteSelectedPoint();
    void OnOptionsChanged();
    void OnScrubChanged(int value);
    void OnTogglePreview();
    void OnPreviewTick();
    void OnBrowseOutput();
    void OnExportMp4();
    void OnCancelExport();
    void OnOpenVideo();

private:
    void ApplyTheme();
    Entity* ActiveRailEntity();
    const Entity* ActiveRailEntity() const;
    bool EvaluateRailAt(float t01, std::array<float, 3>& outPos, std::array<float, 3>& outTgt, std::array<float, 3>& outRotDeg) const;
    void ApplyRailPoseAt(float t01, bool moveViewportCamera);
    void SaveOriginalCamera();
    void RestoreOriginalCamera();
    void StopPreview();

    Scene* scene_ = nullptr;
    QPointer<DX12ViewportWindow> viewport_;
    QString projectDir_;
    uint32_t activeRailId_ = 0;

    QComboBox* railCombo_ = nullptr;
    QCheckBox* closedLoopCheck_ = nullptr;
    QCheckBox* easeCheck_ = nullptr;
    QComboBox* lookModeCombo_ = nullptr;
    QComboBox* trackEntityCombo_ = nullptr;
    QDoubleSpinBox* fovSpin_ = nullptr;

    QPushButton* previewBtn_ = nullptr;
    QSlider* scrubSlider_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QCheckBox* pilotCheck_ = nullptr;
    QTimer previewTimer_;
    bool previewPlaying_ = false;
    float previewT_ = 0.0f;

    QLineEdit* outputEdit_ = nullptr;
    QDoubleSpinBox* durationSpin_ = nullptr;
    QSpinBox* fpsSpin_ = nullptr;
    QCheckBox* hideUiCheck_ = nullptr;
    QPushButton* exportBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    QPushButton* openBtn_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QLabel* statusLabel_ = nullptr;

    bool exporting_ = false;
    bool cancelRequested_ = false;
    QString lastOutputPath_;

    bool savedCamValid_ = false;
    std::array<float, 3> savedCamPos_{0.0f, 3.0f, -8.0f};
    std::array<float, 3> savedCamTgt_{0.0f, 0.5f, 0.0f};
    float savedCamFov_ = 52.0f;
    bool savedDirectPose_ = false;
    bool syncingUi_ = false;
};

} // namespace Pi
