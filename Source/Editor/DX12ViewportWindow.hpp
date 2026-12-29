#pragma once

#include "Core/Camera.hpp"
#include "Core/IRenderer.hpp"
#include "Core/InputSystem.hpp"
#include "Core/Scene.hpp"
#include "Core/TransformGizmo.hpp"

#include <QPoint>
#include <QSet>
#include <QTimer>
#include <QWindow>

#include <chrono>
#include <cstdint>
#include <memory>

namespace Pi {

struct GizmoSnapSettings {
    bool enabled = false;
    float moveStep = 0.5f;
    float rotateStepDeg = 15.0f;
    float scaleStep = 0.25f;
};

class DX12ViewportWindow : public QWindow {
    Q_OBJECT

public:
    explicit DX12ViewportWindow(Scene* scene, GraphicsBackend backend = GraphicsBackend::DX12, QWindow* parent = nullptr);
    ~DX12ViewportWindow() override;

    GraphicsBackend GetGraphicsBackend() const { return activeBackend_; }

    void ShutdownRenderer();

    void SetSelectedEntityId(uint32_t id);
    uint32_t SelectedEntityId() const { return selectedEntityId_; }

    void SetSelectedSplinePoint(int idx);
    int SelectedSplinePoint() const { return selectedSplinePoint_; }

    void SetShowGrid(bool show);
    bool ShowGrid() const { return options_.showGrid; }

    void SetShowSelectionBounds(bool show);
    bool ShowSelectionBounds() const { return options_.showSelectionBounds; }

    void SetShowPhysicsColliders(bool show);
    bool ShowPhysicsColliders() const { return options_.showPhysicsColliders; }

    void SetViewMode(ViewportViewMode mode) { options_.viewMode = mode; RequestRender(); }
    ViewportViewMode GetViewMode() const { return options_.viewMode; }
    void SetCameraPose(const std::array<float, 3>& eye, const std::array<float, 3>& target) {
        camera_.SetDirectPose(eye, target);
        RequestRender();
    }

    void SetShowHud(bool show);
    bool ShowHud() const { return options_.showHud; }

    void SetShowAxisGizmo(bool show) { options_.showAxisGizmo = show; }
    bool ShowAxisGizmo() const { return options_.showAxisGizmo; }
    void SetShowEditorIcons(bool show) { options_.showEditorIcons = show; }
    void EmitParticle(const ParticleDesc& desc) { if (renderer_) renderer_->EmitParticle(desc); }
    void TriggerParciBurst(const Entity& entity, uint32_t count) { if (renderer_) renderer_->TriggerParciBurst(entity, count); }
    uint32_t ParciActiveCount() const { return renderer_ ? renderer_->ParciActiveCount() : 0u; }
    void ClearParticles() { if (renderer_) renderer_->ClearParticles(); }
    void SetRainIntensity(float amount) { if (renderer_) renderer_->SetRainIntensity(amount); }
    void SetPostEffects(float radialBlur, float chromaticAberration, float vignette = 0.25f) {
        if (renderer_) renderer_->SetPostEffects(radialBlur, chromaticAberration, vignette);
    }
    void SetTechniqueEnabled(uint32_t index, bool enabled) { if (renderer_) renderer_->SetTechniqueEnabled(index, enabled); }
    bool IsTechniqueEnabled(uint32_t index) const { return renderer_ ? renderer_->IsTechniqueEnabled(index) : false; }
    void SetGrassEnabled(bool enabled) { if (renderer_) renderer_->SetGrassEnabled(enabled); }
    void SetGrassMask(const std::string& texturePath, float halfExtent) { if (renderer_) renderer_->SetGrassMask(texturePath, halfExtent); }
    void SetGrassHeightmap(const std::string& texturePath, float halfExtent, float minY, float maxY) {
        if (renderer_) renderer_->SetGrassHeightmap(texturePath, halfExtent, minY, maxY);
    }
    void InvalidateTexture(const std::string& texturePath) { if (renderer_) renderer_->InvalidateTexture(texturePath); }
    void InvalidateMesh(const std::string& meshPath) { if (renderer_) renderer_->InvalidateMesh(meshPath); }
    void SetDebugNavPath(const std::vector<std::array<float, 3>>& points) { if (renderer_) renderer_->SetDebugNavPath(points); }
    void SetSculptModeActive(bool active) { sculptModeActive_ = active; sculptDragging_ = false; }
    bool IsSculptModeActive() const { return sculptModeActive_; }
    void SetPlacementModeActive(bool active) { placementModeActive_ = active; }
    bool IsPlacementModeActive() const { return placementModeActive_; }
    void StampGrass(float worldX, float worldZ, float radius, float dirX, float dirZ) {
        if (renderer_) renderer_->StampGrass(worldX, worldZ, radius, dirX, dirZ);
    }
    void SetMirrorView(bool enabled, const std::array<float, 3>& eyePos, const std::array<float, 3>& targetPos,
                       float rectX, float rectY, float rectW, float rectH,
                       const std::vector<std::string>& excludeNames = {}) {
        if (renderer_) renderer_->SetMirrorView(enabled, eyePos, targetPos, rectX, rectY, rectW, rectH, excludeNames);
    }
    bool DeformEntityMesh(uint32_t entityId, const std::string& meshPath,
                          const std::array<float, 3>& localAt, const std::array<float, 3>& localDir,
                          float radius, float depth) {
        return renderer_ ? renderer_->DeformEntityMesh(entityId, meshPath, localAt, localDir, radius, depth) : false;
    }
    void ResetEntityDeform(uint32_t entityId) { if (renderer_) renderer_->ResetEntityDeform(entityId); }
    void ClearAllDeforms() { if (renderer_) renderer_->ClearAllDeforms(); }
    void ClearGameHud() { if (renderer_) renderer_->ClearGameHud(); }
    void AddGameHudCmd(const HudDrawCmd& cmd) { if (renderer_) renderer_->AddGameHudCmd(cmd); }

    void SetFrustumCulling(bool enabled);
    bool FrustumCulling() const { return options_.frustumCulling; }

    void SetShowAiDebug(bool show) { options_.showAiDebug = show; RequestRender(); }
    bool ShowAiDebug() const { return options_.showAiDebug; }
    void SetAiDebugState(const std::vector<std::pair<uint32_t, uint32_t>>& perceivedPairs,
                         const std::vector<std::array<float, 4>>& noiseRings) {
        if (renderer_) renderer_->SetAiDebugState(perceivedPairs, noiseRings);
    }

    bool PreInitialize(uint32_t fallbackWidth, uint32_t fallbackHeight);

    void SetGizmoMode(GizmoMode mode);
    GizmoMode GetGizmoMode() const { return options_.gizmoMode; }

    void SetShowTransformGizmo(bool show);
    bool ShowTransformGizmo() const { return options_.showTransformGizmo; }

    void SetGizmoSnap(const GizmoSnapSettings& snap) { snapSettings_ = snap; }
    const GizmoSnapSettings& GetGizmoSnap() const { return snapSettings_; }

    void SetHudOverlayInfo(const std::string& header, std::vector<std::string> lines);
    void RequestScreenshot(const std::string& pngPath);
    bool RenderNowAndCapture(const std::string& pngPath);
    bool RenderNowToRgba(ImageRGBA& outRgba, const RenderOptions* overrideOptions = nullptr);
    void SetCameraPathPreview(
        const std::vector<std::array<float, 3>>& curvePoints,
        const std::vector<std::array<float, 3>>& keyframePoints);
    void SetRenderTimerPaused(bool paused);
    bool SetMsaaSamples(uint32_t samples) { return renderer_ ? renderer_->SetMsaaSamples(samples) : false; }
    uint32_t GetMsaaSamples() const { return renderer_ ? renderer_->GetMsaaSamples() : 1u; }
    uint32_t GetMaxSupportedMsaaSamples() const { return renderer_ ? renderer_->GetMaxSupportedMsaaSamples() : 1u; }
    bool SetDlssMode(DlssMode mode) { return renderer_ ? renderer_->SetDlssMode(mode) : false; }
    DlssMode GetDlssMode() const { return renderer_ ? renderer_->GetDlssMode() : DlssMode::Off; }
    bool IsDlssSupported() const { return renderer_ ? renderer_->IsDlssSupported() : false; }
    std::string GetDlssStatus() const { return renderer_ ? renderer_->Stats().dlssStatus : std::string("Renderer not initialized"); }

    void FocusOnSelected();
    void SetLockedEntityId(uint32_t id);
    uint32_t LockedEntityId() const { return lockedEntityId_; }
    void ResetCamera();

    void SetInputSystem(InputSystem* input) { inputSystem_ = input; }
    void SetPlayCameraActive(bool active);
    bool IsPlayCameraActive() const { return playCameraActive_; }
    void AddCameraShake(float trauma, float durationSec = 0.6f) { camera_.AddShake(trauma, 22.0f, durationSec); }
    void ClearCameraShake() { camera_.ClearShake(); }

    void SetMoveSpeed(float speed);
    float MoveSpeed() const { return moveSpeed_; }

    bool IsRendererInitialized() const { return renderer_ && renderer_->IsInitialized(); }
    void GetAssetStreamingStatus(uint32_t& outPending, uint32_t& outCompleted, uint32_t& outTotal) const {
        if (renderer_) renderer_->GetAssetStreamingStatus(outPending, outCompleted, outTotal);
        else { outPending = 0; outCompleted = 0; outTotal = 0; }
    }
    const RenderStats& RendererStats() const {
        static const RenderStats kEmpty{};
        return renderer_ ? renderer_->Stats() : kEmpty;
    }
    const Camera& GetCamera() const { return camera_; }
    Camera& GetCameraMutable() { return camera_; }

    void RequestRender();

signals:
    void frameStepped(float deltaTimeSec);
    void entityPicked(uint32_t entityId);
    void contextMenuRequested(const QPoint& globalPos);
    void deleteSelectedRequested();
    void gizmoModeChanged(GizmoMode mode);
    void gizmoEditStarted();
    void entityTransformChanged(uint32_t entityId);
    void splinePointSelected(uint32_t entityId, int pointIndex);
    void splinePointMoved(uint32_t entityId, int pointIndex);
    void splinePointAdded(uint32_t entityId, int pointIndex);
    void splinePointDeleted(uint32_t entityId, int pointIndex);
    void moveSpeedChanged(float speed);
    void cameraLockChanged(uint32_t entityId);
    void viewportSculptClick(float mouseX, float mouseY, float viewW, float viewH, bool isDrag);
    void viewportPlaceClick(float mouseX, float mouseY, float viewW, float viewH);
    void rendererReady(bool success, const QString& errorMessage);

protected:
    void exposeEvent(QExposeEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private slots:
    void OnRenderTick();

private:
    bool EnsureInitialized();
    void UpdatePhysicalSize(uint32_t& outW, uint32_t& outH) const;
    void ProcessKeyboardMovement(float dtSec);

    Scene* scene_ = nullptr;
    InputSystem* inputSystem_ = nullptr;
    bool playCameraActive_ = false;
    float moveSpeed_ = 12.0f;
    Camera camera_;
    GraphicsBackend activeBackend_ = GraphicsBackend::DX12;
    std::unique_ptr<IRenderer> renderer_;
    RenderOptions options_{};
    uint32_t selectedEntityId_ = 0;
    uint32_t lockedEntityId_ = 0;

    QTimer renderTimer_;
    std::chrono::steady_clock::time_point lastTickTime_{};
    bool hasLastTick_ = false;
    bool initAttempted_ = false;
    bool shuttingDown_ = false;

    // Input & gizmo drag state
    bool leftDragging_ = false;
    bool rightDragging_ = false;
    bool middleDragging_ = false;
    bool orbitActive_ = false;
    bool gizmoDragging_ = false;
    int selectedSplinePoint_ = -1;
    bool splinePointDragging_ = false;
    std::array<float, 3> dragStartSplinePt_{0.0f, 0.0f, 0.0f};
    bool sculptModeActive_ = false;
    bool sculptDragging_ = false;
    bool placementModeActive_ = false;
    std::chrono::steady_clock::time_point lastSculptEmitTime_{};
    GizmoAxis activeGizmoAxis_ = GizmoAxis::None;
    GizmoAxis hoveredGizmoAxis_ = GizmoAxis::None;
    GizmoSnapSettings snapSettings_{};
    TransformComponent dragStartTransform_{};
    std::array<float, 3> dragStartWorldPos_{0.0f, 0.0f, 0.0f};
    bool dragStartHasParent_ = false;
    std::array<float, 16> dragStartInvParentWorld_{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    float dragStartScalar_ = 0.0f;
    float dragStartAngleDeg_ = 0.0f;
    QPoint lastMousePos_;
    QPoint leftPressPos_;
    QPoint rightPressPos_;
    QSet<int> pressedKeys_;
};

} // namespace Pi
