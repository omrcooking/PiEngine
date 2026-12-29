#include "Editor/DX12ViewportWindow.hpp"
#include "Core/Logger.hpp"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QExposeEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QTableWidget>
#include <QTextEdit>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QWidget>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace Pi {

namespace {

bool IsTextInputFocused() {
    QWidget* fw = QApplication::focusWidget();
    if (!fw) return false;
    if (qobject_cast<QLineEdit*>(fw) ||
        qobject_cast<QPlainTextEdit*>(fw) ||
        qobject_cast<QTextEdit*>(fw) ||
        qobject_cast<QAbstractSpinBox*>(fw)) {
        return true;
    }
    if (auto* cb = qobject_cast<QComboBox*>(fw)) {
        return cb->isEditable();
    }
    return false;
}

bool IsListOrTreeFocused() {
    QWidget* fw = QApplication::focusWidget();
    if (!fw) return false;
    return qobject_cast<QTreeWidget*>(fw) ||
           qobject_cast<QListWidget*>(fw) ||
           qobject_cast<QTableWidget*>(fw);
}

bool IsButtonFocused() {
    QWidget* fw = QApplication::focusWidget();
    return fw && qobject_cast<QAbstractButton*>(fw) != nullptr;
}

bool IsOurProcessForeground() {
#ifdef _WIN32
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
#else
    return true;
#endif
}

KeyCode QtKeyToPiKey(int qtKey) {
    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z) {
        return static_cast<KeyCode>(static_cast<uint16_t>(KeyCode::A) + (qtKey - Qt::Key_A));
    }
    if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) {
        return static_cast<KeyCode>(static_cast<uint16_t>(KeyCode::Num0) + (qtKey - Qt::Key_0));
    }
    switch (qtKey) {
    case Qt::Key_Up:        return KeyCode::Up;
    case Qt::Key_Down:      return KeyCode::Down;
    case Qt::Key_Left:      return KeyCode::Left;
    case Qt::Key_Right:     return KeyCode::Right;
    case Qt::Key_Space:     return KeyCode::Space;
    case Qt::Key_Shift:     return KeyCode::Shift;
    case Qt::Key_Control:   return KeyCode::Ctrl;
    case Qt::Key_Alt:       return KeyCode::Alt;
    case Qt::Key_Return:
    case Qt::Key_Enter:     return KeyCode::Enter;
    case Qt::Key_Escape:    return KeyCode::Escape;
    case Qt::Key_Tab:       return KeyCode::Tab;
    case Qt::Key_Backspace: return KeyCode::Backspace;
    case Qt::Key_Delete:    return KeyCode::Delete;
    case Qt::Key_Home:      return KeyCode::Home;
    case Qt::Key_F1:        return KeyCode::F1;
    case Qt::Key_F2:        return KeyCode::F2;
    case Qt::Key_F3:        return KeyCode::F3;
    case Qt::Key_F4:        return KeyCode::F4;
    case Qt::Key_F5:        return KeyCode::F5;
    case Qt::Key_F6:        return KeyCode::F6;
    case Qt::Key_F7:        return KeyCode::F7;
    case Qt::Key_F8:        return KeyCode::F8;
    case Qt::Key_F9:        return KeyCode::F9;
    case Qt::Key_F10:       return KeyCode::F10;
    case Qt::Key_F11:       return KeyCode::F11;
    case Qt::Key_F12:       return KeyCode::F12;
    default:                return KeyCode::Unknown;
    }
}

} // namespace

DX12ViewportWindow::DX12ViewportWindow(Scene* scene, GraphicsBackend backend, QWindow* parent)
    : QWindow(parent), scene_(scene), activeBackend_(backend) {
    switch (activeBackend_) {
    case GraphicsBackend::Vulkan: setSurfaceType(QSurface::VulkanSurface); break;
    case GraphicsBackend::OpenGL: setSurfaceType(QSurface::OpenGLSurface); break;
    case GraphicsBackend::Metal:  setSurfaceType(QSurface::MetalSurface); break;
    case GraphicsBackend::DX12:
    case GraphicsBackend::DX11:
    default:                      setSurfaceType(QSurface::Direct3DSurface); break;
    }
    setMinimumSize(QSize(320, 200));

    std::string createErr;
    renderer_ = CreateRenderer(activeBackend_, createErr);
    if (!renderer_) {
        Logger::Instance().Error(std::string(GraphicsBackendName(activeBackend_)) + " creation failed: " + createErr);
    }

    renderTimer_.setTimerType(Qt::PreciseTimer);
    renderTimer_.setInterval(16);
    connect(&renderTimer_, &QTimer::timeout, this, &DX12ViewportWindow::OnRenderTick);
}

DX12ViewportWindow::~DX12ViewportWindow() {
    ShutdownRenderer();
}

void DX12ViewportWindow::ShutdownRenderer() {
    if (shuttingDown_) {
        return;
    }
    shuttingDown_ = true;
    renderTimer_.stop();
    if (renderer_) renderer_->Shutdown();
}

void DX12ViewportWindow::SetSelectedEntityId(uint32_t id) {
    if (id != selectedEntityId_) {
        selectedSplinePoint_ = -1;
        options_.selectedSplinePointIndex = -1;
        splinePointDragging_ = false;
    }
    selectedEntityId_ = id;
}

void DX12ViewportWindow::SetSelectedSplinePoint(int idx) {
    selectedSplinePoint_ = idx;
    options_.selectedSplinePointIndex = idx;
}

void DX12ViewportWindow::SetShowGrid(bool show) {
    options_.showGrid = show;
}

void DX12ViewportWindow::SetShowSelectionBounds(bool show) {
    options_.showSelectionBounds = show;
}

void DX12ViewportWindow::SetShowPhysicsColliders(bool show) {
    options_.showPhysicsColliders = show;
}

void DX12ViewportWindow::SetShowHud(bool show) {
    options_.showHud = show;
}

void DX12ViewportWindow::SetFrustumCulling(bool enabled) {
    options_.frustumCulling = enabled;
}

bool DX12ViewportWindow::PreInitialize(uint32_t fallbackWidth, uint32_t fallbackHeight) {
    if (renderer_ && renderer_->IsInitialized()) return true;
    if (initAttempted_ || shuttingDown_) return false;
    initAttempted_ = true;

    if (!renderer_) {
        const QString err = QString("%1 renderer could not be created on this host.").arg(GraphicsBackendName(activeBackend_));
        emit rendererReady(false, err);
        return false;
    }

    const uint32_t w = std::max(fallbackWidth, 320u);
    const uint32_t h = std::max(fallbackHeight, 200u);
    void* hwnd = reinterpret_cast<void*>(winId());
    std::string error;
    const bool ok = renderer_->Initialize(hwnd, w, h, error);
    if (!ok) {
        Logger::Instance().Error(std::string(GraphicsBackendName(activeBackend_)) + " initialization failed: " + error);
        emit rendererReady(false, QString::fromStdString(error));
        return false;
    }
    renderer_->SetAsyncAssetStreaming(true);
    if (scene_) {
        renderer_->RenderFrame(*scene_, camera_, selectedEntityId_, options_);
    }
    emit rendererReady(true, QString());
    return true;
}

void DX12ViewportWindow::SetGizmoMode(GizmoMode mode) {
    options_.gizmoMode = mode;
    hoveredGizmoAxis_ = GizmoAxis::None;
    activeGizmoAxis_ = GizmoAxis::None;
    options_.highlightedAxis = GizmoAxis::None;
    gizmoDragging_ = false;
    emit gizmoModeChanged(mode);
}

void DX12ViewportWindow::SetShowTransformGizmo(bool show) {
    options_.showTransformGizmo = show;
}

void DX12ViewportWindow::SetHudOverlayInfo(const std::string& header, std::vector<std::string> lines) {
    options_.hudHeader = header;
    options_.hudLines = std::move(lines);
}

void DX12ViewportWindow::RequestScreenshot(const std::string& pngPath) {
    if (!renderer_) return;
    renderer_->RequestScreenshot(pngPath);
    RequestRender();
}

bool DX12ViewportWindow::RenderNowAndCapture(const std::string& pngPath) {
    if (shuttingDown_ || !scene_ || !EnsureInitialized() || !renderer_) return false;
    renderer_->FlushAsyncAssets(*scene_);
    renderer_->RequestScreenshot(pngPath);
    return renderer_->RenderFrame(*scene_, camera_, selectedEntityId_, options_);
}

bool DX12ViewportWindow::RenderNowToRgba(ImageRGBA& outRgba, const RenderOptions* overrideOptions) {
    if (shuttingDown_ || !scene_ || !EnsureInitialized() || !renderer_) return false;
    const RenderOptions& opts = overrideOptions ? *overrideOptions : options_;
    return renderer_->CaptureFrameRgba(*scene_, camera_, selectedEntityId_, opts, outRgba);
}

void DX12ViewportWindow::SetCameraPathPreview(
    const std::vector<std::array<float, 3>>& curvePoints,
    const std::vector<std::array<float, 3>>& keyframePoints) {
    if (renderer_) renderer_->SetCameraPathPreview(curvePoints, keyframePoints);
}

void DX12ViewportWindow::SetRenderTimerPaused(bool paused) {
    if (paused) {
        renderTimer_.stop();
    } else if (!shuttingDown_ && isExposed() && !renderTimer_.isActive()) {
        hasLastTick_ = false;
        renderTimer_.start();
    }
}

void DX12ViewportWindow::FocusOnSelected() {
    if (!scene_) {
        return;
    }
    if (const Entity* entity = scene_->FindEntity(selectedEntityId_)) {
        const TransformComponent wt = scene_->ComputeWorldTransform(entity->id);
        const float maxScale = std::max({
            std::fabs(wt.scale[0]),
            std::fabs(wt.scale[1]),
            std::fabs(wt.scale[2]),
            0.5f
        });
        camera_.FocusOn(wt.position, maxScale * 3.8f);
    }
}

void DX12ViewportWindow::SetPlayCameraActive(bool active) {
    playCameraActive_ = active;
    if (!active) {
        camera_.ClearDirectPose();
        camera_.ClearShake();
    }
}

void DX12ViewportWindow::SetMoveSpeed(float speed) {
    const float clamped = std::clamp(speed, 0.5f, 250.0f);
    if (std::fabs(clamped - moveSpeed_) > 1e-4f) {
        moveSpeed_ = clamped;
        emit moveSpeedChanged(moveSpeed_);
    }
}

void DX12ViewportWindow::SetLockedEntityId(uint32_t id) {
    if (id != 0 && scene_ && !scene_->FindEntity(id)) {
        id = 0;
    }
    if (lockedEntityId_ == id) {
        if (id != 0 && scene_ && !playCameraActive_) {
            camera_.LookAtPoint(scene_->ComputeWorldTransform(id).position);
        }
        return;
    }
    lockedEntityId_ = id;
    if (lockedEntityId_ != 0 && scene_ && !playCameraActive_) {
        camera_.LookAtPoint(scene_->ComputeWorldTransform(lockedEntityId_).position);
    }
    emit cameraLockChanged(lockedEntityId_);
}

void DX12ViewportWindow::ResetCamera() {
    SetLockedEntityId(0);
    camera_.Reset();
}

void DX12ViewportWindow::RequestRender() {
    if (!shuttingDown_ && isExposed() && EnsureInitialized() && scene_ && renderer_) {
        renderer_->RenderFrame(*scene_, camera_, selectedEntityId_, options_);
    }
}

void DX12ViewportWindow::UpdatePhysicalSize(uint32_t& outW, uint32_t& outH) const {
    const qreal dpr = devicePixelRatio();
    outW = static_cast<uint32_t>(std::max(1, qRound(width() * dpr)));
    outH = static_cast<uint32_t>(std::max(1, qRound(height() * dpr)));
}

bool DX12ViewportWindow::EnsureInitialized() {
    if (renderer_ && renderer_->IsInitialized()) {
        return true;
    }
    if (initAttempted_ || shuttingDown_) {
        return false;
    }
    if (!renderer_) {
        initAttempted_ = true;
        emit rendererReady(false, QString("%1 renderer is unavailable on this host.").arg(GraphicsBackendName(activeBackend_)));
        return false;
    }

    uint32_t w = 0;
    uint32_t h = 0;
    UpdatePhysicalSize(w, h);
    if (w < 4 || h < 4) {
        return false;
    }

    initAttempted_ = true;
    void* hwnd = reinterpret_cast<void*>(winId());
    std::string error;
    const bool ok = renderer_->Initialize(hwnd, w, h, error);
    if (!ok) {
        Logger::Instance().Error(std::string(GraphicsBackendName(activeBackend_)) + " initialization failed: " + error);
        emit rendererReady(false, QString::fromStdString(error));
        return false;
    }
    renderer_->SetAsyncAssetStreaming(true);

    emit rendererReady(true, QString());
    return true;
}

void DX12ViewportWindow::exposeEvent(QExposeEvent* event) {
    Q_UNUSED(event);
    if (shuttingDown_) {
        return;
    }
    if (isExposed()) {
        if (EnsureInitialized() && renderer_) {
            uint32_t w = 0;
            uint32_t h = 0;
            UpdatePhysicalSize(w, h);
            renderer_->Resize(w, h);
            if (!renderTimer_.isActive()) {
                hasLastTick_ = false;
                renderTimer_.start();
            }
            RequestRender();
        }
    } else {
        renderTimer_.stop();
    }
}

void DX12ViewportWindow::resizeEvent(QResizeEvent* event) {
    Q_UNUSED(event);
    if (shuttingDown_ || !renderer_ || !renderer_->IsInitialized()) {
        return;
    }
    uint32_t w = 0;
    uint32_t h = 0;
    UpdatePhysicalSize(w, h);
    renderer_->Resize(w, h);
}

void DX12ViewportWindow::mousePressEvent(QMouseEvent* event) {
    if (QWidget* fw = QApplication::focusWidget()) {
        fw->clearFocus();
    }
    requestActivate();
#ifdef _WIN32
    SetFocus(reinterpret_cast<HWND>(winId()));
#endif
    lastMousePos_ = event->position().toPoint();
    if (inputSystem_) {
        if (event->button() == Qt::LeftButton) inputSystem_->FeedMouseButton(MouseButton::Left, true);
        else if (event->button() == Qt::RightButton) inputSystem_->FeedMouseButton(MouseButton::Right, true);
        else if (event->button() == Qt::MiddleButton) inputSystem_->FeedMouseButton(MouseButton::Middle, true);
    }

    if (event->button() == Qt::LeftButton) {
        if (event->modifiers().testFlag(Qt::AltModifier)) {
            orbitActive_ = true;
            return;
        }
        if (sculptModeActive_) {
            sculptDragging_ = true;
            lastSculptEmitTime_ = std::chrono::steady_clock::now();
            emit viewportSculptClick(
                static_cast<float>(event->position().x()),
                static_cast<float>(event->position().y()),
                static_cast<float>(std::max(1, width())),
                static_cast<float>(std::max(1, height())),
                false);
            return;
        }
        if (placementModeActive_) {
            emit viewportPlaceClick(
                static_cast<float>(event->position().x()),
                static_cast<float>(event->position().y()),
                static_cast<float>(std::max(1, width())),
                static_cast<float>(std::max(1, height())));
            return;
        }

        // Interactive 3D Spline control-point picking, Shift+Click extension, and XYZ gizmo dragging
        if (options_.showEditorIcons && scene_) {
            if (Entity* entity = scene_->FindEntity(selectedEntityId_); entity && entity->visible && entity->spline.enabled) {
                const float vw = static_cast<float>(std::max(1, width()));
                const float vh = static_cast<float>(std::max(1, height()));
                const float mx = static_cast<float>(event->position().x());
                const float my = static_cast<float>(event->position().y());

                // 1. Check XYZ Translate gizmo on currently selected spline control point
                if (options_.showTransformGizmo && selectedSplinePoint_ >= 0 &&
                    static_cast<size_t>(selectedSplinePoint_) < entity->spline.points.size()) {
                    const auto& pt = entity->spline.points[static_cast<size_t>(selectedSplinePoint_)];
                    const GizmoAxis hit = TransformGizmo::HitTestAtPoint(camera_, pt, GizmoMode::Translate, mx, my, vw, vh);
                    if (hit != GizmoAxis::None) {
                        float s = 0.0f;
                        if (TransformGizmo::ComputeAxisProjection(camera_, pt, hit, mx, my, vw, vh, s)) {
                            activeGizmoAxis_ = hit;
                            options_.highlightedAxis = hit;
                            dragStartSplinePt_ = pt;
                            dragStartScalar_ = s;
                            splinePointDragging_ = true;
                            setCursor(Qt::ClosedHandCursor);
                            emit gizmoEditStarted();
                            return;
                        }
                    }
                }

                // 2. Shift+Click appends a new 3D control point on the horizontal plane of the last point
                if (event->modifiers().testFlag(Qt::ShiftModifier)) {
                    std::array<float, 3> ro{}, rd{};
                    TransformGizmo::ScreenToRay(camera_, mx, my, vw, vh, ro, rd);
                    const float planeY = entity->spline.points.empty() ? 2.5f : entity->spline.points.back()[1];
                    if (std::fabs(rd[1]) > 1e-4f) {
                        const float t = (planeY - ro[1]) / rd[1];
                        if (t > 0.2f && t < 800.0f) {
                            const std::array<float, 3> newPt{ro[0] + rd[0] * t, planeY, ro[2] + rd[2] * t};
                            emit gizmoEditStarted();
                            entity->spline.points.push_back(newPt);
                            const int newIdx = static_cast<int>(entity->spline.points.size()) - 1;
                            SetSelectedSplinePoint(newIdx);
                            emit splinePointAdded(entity->id, newIdx);
                            return;
                        }
                    }
                }

                // 3. Click any control-point diamond (within 16 px) to select it & move the XYZ gizmo there
                int bestIdx = -1;
                float bestDist = 16.0f;
                for (size_t i = 0; i < entity->spline.points.size(); ++i) {
                    float sx = 0.0f, sy = 0.0f;
                    if (!TransformGizmo::ProjectToScreen(camera_, entity->spline.points[i], vw, vh, sx, sy)) continue;
                    const float d = std::hypot(mx - sx, my - sy);
                    if (d < bestDist) {
                        bestDist = d;
                        bestIdx = static_cast<int>(i);
                    }
                }
                if (bestIdx >= 0) {
                    SetSelectedSplinePoint(bestIdx);
                    emit splinePointSelected(entity->id, bestIdx);
                    return;
                }
            }
        }

        // Check interactive 3D gizmo hit first.
        if (options_.showTransformGizmo && scene_) {
            if (Entity* entity = scene_->FindEntity(selectedEntityId_); entity && scene_->IsWorldVisible(entity->id)) {
                const float vw = static_cast<float>(std::max(1, width()));
                const float vh = static_cast<float>(std::max(1, height()));
                const std::array<float, 3> worldPos = scene_->ComputeWorldTransform(entity->id).position;
                const GizmoAxis hit = TransformGizmo::HitTestAtPoint(
                    camera_, worldPos, options_.gizmoMode,
                    static_cast<float>(event->position().x()),
                    static_cast<float>(event->position().y()),
                    vw, vh);
                if (hit != GizmoAxis::None) {
                    activeGizmoAxis_ = hit;
                    options_.highlightedAxis = hit;
                    dragStartTransform_ = entity->transform;
                    dragStartWorldPos_ = worldPos;
                    dragStartHasParent_ = false;
                    if (entity->parentId != 0) {
                        const std::array<float, 16> pm = scene_->ComputeWorldMatrix(entity->parentId);
                        const DirectX::XMFLOAT4X4 pmf(pm.data());
                        const DirectX::XMMATRIX parentMat = DirectX::XMLoadFloat4x4(&pmf);
                        DirectX::XMVECTOR det{};
                        const DirectX::XMMATRIX invParent = DirectX::XMMatrixInverse(&det, parentMat);
                        if (std::fabs(DirectX::XMVectorGetX(det)) > 1e-8f) {
                            DirectX::XMFLOAT4X4 invF{};
                            DirectX::XMStoreFloat4x4(&invF, invParent);
                            dragStartInvParentWorld_ = {
                                invF._11, invF._12, invF._13, invF._14,
                                invF._21, invF._22, invF._23, invF._24,
                                invF._31, invF._32, invF._33, invF._34,
                                invF._41, invF._42, invF._43, invF._44
                            };
                            dragStartHasParent_ = true;
                        }
                    }

                    bool ok = false;
                    if (options_.gizmoMode == GizmoMode::Rotate) {
                        ok = TransformGizmo::ComputeAxisAngleDeg(
                            camera_, dragStartWorldPos_, hit,
                            static_cast<float>(event->position().x()),
                            static_cast<float>(event->position().y()),
                            vw, vh, dragStartAngleDeg_);
                    } else {
                        ok = TransformGizmo::ComputeAxisProjection(
                            camera_, dragStartWorldPos_, hit,
                            static_cast<float>(event->position().x()),
                            static_cast<float>(event->position().y()),
                            vw, vh, dragStartScalar_);
                    }

                    if (ok) {
                        gizmoDragging_ = true;
                        setCursor(Qt::ClosedHandCursor);
                        emit gizmoEditStarted();
                        return;
                    }
                    activeGizmoAxis_ = GizmoAxis::None;
                }
            }
        }

        leftDragging_ = true;
        leftPressPos_ = lastMousePos_;
    } else if (event->button() == Qt::RightButton) {
        rightDragging_ = true;
        rightPressPos_ = lastMousePos_;
    } else if (event->button() == Qt::MiddleButton) {
        middleDragging_ = true;
    }
}

void DX12ViewportWindow::mouseMoveEvent(QMouseEvent* event) {
    const QPoint current = event->position().toPoint();
    const QPoint delta = current - lastMousePos_;
    lastMousePos_ = current;
    if (inputSystem_) {
        inputSystem_->FeedMouseMove(static_cast<float>(event->position().x()), static_cast<float>(event->position().y()));
    }

    if (sculptDragging_ && sculptModeActive_) {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastSculptEmitTime_).count();
        if (elapsedMs >= 120) {
            lastSculptEmitTime_ = now;
            emit viewportSculptClick(
                static_cast<float>(event->position().x()),
                static_cast<float>(event->position().y()),
                static_cast<float>(std::max(1, width())),
                static_cast<float>(std::max(1, height())),
                true);
        }
        return;
    }

    if (splinePointDragging_ && scene_ && activeGizmoAxis_ != GizmoAxis::None) {
        if (Entity* entity = scene_->FindEntity(selectedEntityId_);
            entity && entity->spline.enabled && selectedSplinePoint_ >= 0 &&
            static_cast<size_t>(selectedSplinePoint_) < entity->spline.points.size()) {
            const float vw = static_cast<float>(std::max(1, width()));
            const float vh = static_cast<float>(std::max(1, height()));
            const float mx = static_cast<float>(event->position().x());
            const float my = static_cast<float>(event->position().y());
            const int axisIdx = static_cast<int>(activeGizmoAxis_) - 1;
            const bool doSnap = snapSettings_.enabled || event->modifiers().testFlag(Qt::ControlModifier);
            auto snapVal = [](float v, float step) {
                return (step > 1e-5f) ? std::round(v / step) * step : v;
            };
            float s = 0.0f;
            if (TransformGizmo::ComputeAxisProjection(camera_, dragStartSplinePt_, activeGizmoAxis_, mx, my, vw, vh, s)) {
                const float raw = dragStartSplinePt_[axisIdx] + (s - dragStartScalar_);
                entity->spline.points[static_cast<size_t>(selectedSplinePoint_)][axisIdx] =
                    doSnap ? snapVal(raw, snapSettings_.moveStep) : raw;
                emit splinePointMoved(entity->id, selectedSplinePoint_);
            }
        }
        return;
    }

    if (gizmoDragging_ && scene_ && activeGizmoAxis_ != GizmoAxis::None) {
        if (Entity* entity = scene_->FindEntity(selectedEntityId_)) {
            const float vw = static_cast<float>(std::max(1, width()));
            const float vh = static_cast<float>(std::max(1, height()));
            const float mx = static_cast<float>(event->position().x());
            const float my = static_cast<float>(event->position().y());
            const int axisIdx = static_cast<int>(activeGizmoAxis_) - 1; // X=0, Y=1, Z=2

            const bool doSnap = snapSettings_.enabled || event->modifiers().testFlag(Qt::ControlModifier);
            auto snapVal = [](float v, float step) {
                return (step > 1e-5f) ? std::round(v / step) * step : v;
            };

            if (options_.gizmoMode == GizmoMode::Translate) {
                float s = 0.0f;
                if (TransformGizmo::ComputeAxisProjection(camera_, dragStartWorldPos_, activeGizmoAxis_, mx, my, vw, vh, s)) {
                    const float d = s - dragStartScalar_;
                    if (dragStartHasParent_) {
                        std::array<float, 3> targetWorld = dragStartWorldPos_;
                        const float rawWorld = dragStartWorldPos_[axisIdx] + d;
                        targetWorld[axisIdx] = doSnap ? snapVal(rawWorld, snapSettings_.moveStep) : rawWorld;
                        const DirectX::XMFLOAT4X4 invF(dragStartInvParentWorld_.data());
                        const DirectX::XMMATRIX invParent = DirectX::XMLoadFloat4x4(&invF);
                        const DirectX::XMVECTOR tw = DirectX::XMVectorSet(targetWorld[0], targetWorld[1], targetWorld[2], 1.0f);
                        const DirectX::XMVECTOR lv = DirectX::XMVector3TransformCoord(tw, invParent);
                        DirectX::XMFLOAT3 lf{};
                        DirectX::XMStoreFloat3(&lf, lv);
                        entity->transform.position = {lf.x, lf.y, lf.z};
                    } else {
                        const float raw = dragStartTransform_.position[axisIdx] + d;
                        entity->transform.position[axisIdx] = doSnap ? snapVal(raw, snapSettings_.moveStep) : raw;
                    }
                    emit entityTransformChanged(entity->id);
                }
            } else if (options_.gizmoMode == GizmoMode::Scale) {
                float s = 0.0f;
                if (TransformGizmo::ComputeAxisProjection(camera_, dragStartWorldPos_, activeGizmoAxis_, mx, my, vw, vh, s)) {
                    const float d = s - dragStartScalar_;
                    const float raw = dragStartTransform_.scale[axisIdx] + d;
                    entity->transform.scale[axisIdx] = std::max(0.05f, doSnap ? snapVal(raw, snapSettings_.scaleStep) : raw);
                    emit entityTransformChanged(entity->id);
                }
            } else if (options_.gizmoMode == GizmoMode::Rotate) {
                float angle = 0.0f;
                if (TransformGizmo::ComputeAxisAngleDeg(camera_, dragStartWorldPos_, activeGizmoAxis_, mx, my, vw, vh, angle)) {
                    float dAngle = angle - dragStartAngleDeg_;
                    while (dAngle > 180.0f) dAngle -= 360.0f;
                    while (dAngle < -180.0f) dAngle += 360.0f;
                    const float raw = dragStartTransform_.rotationDeg[axisIdx] + dAngle;
                    entity->transform.rotationDeg[axisIdx] = doSnap ? snapVal(raw, snapSettings_.rotateStepDeg) : raw;
                    emit entityTransformChanged(entity->id);
                }
            }
        }
        return;
    }

    if (orbitActive_) {
        camera_.Orbit(-static_cast<float>(delta.x()) * 0.35f, static_cast<float>(delta.y()) * 0.35f);
        return;
    }
    if (middleDragging_ || (rightDragging_ && (event->modifiers().testFlag(Qt::ShiftModifier) || leftDragging_))) {
        camera_.Pan(-static_cast<float>(delta.x()), static_cast<float>(delta.y()));
        return;
    }
    if (rightDragging_) {
        if (!playCameraActive_ && lockedEntityId_ != 0) {
            camera_.Orbit(-static_cast<float>(delta.x()) * 0.25f, static_cast<float>(delta.y()) * 0.25f);
        } else {
            camera_.FlyLook(-static_cast<float>(delta.x()) * 0.30f, static_cast<float>(delta.y()) * 0.30f);
        }
        return;
    }

    // Update hover highlight on selected entity's gizmo (or active spline point's XYZ gizmo).
    if (options_.showTransformGizmo && scene_) {
        if (const Entity* entity = scene_->FindEntity(selectedEntityId_); entity && scene_->IsWorldVisible(entity->id)) {
            GizmoAxis hover = GizmoAxis::None;
            if (entity->spline.enabled && selectedSplinePoint_ >= 0 &&
                static_cast<size_t>(selectedSplinePoint_) < entity->spline.points.size()) {
                hover = TransformGizmo::HitTestAtPoint(
                    camera_, entity->spline.points[static_cast<size_t>(selectedSplinePoint_)],
                    GizmoMode::Translate,
                    static_cast<float>(event->position().x()),
                    static_cast<float>(event->position().y()),
                    static_cast<float>(std::max(1, width())),
                    static_cast<float>(std::max(1, height())));
            } else {
                const std::array<float, 3> worldPos = scene_->ComputeWorldTransform(entity->id).position;
                hover = TransformGizmo::HitTestAtPoint(
                    camera_, worldPos, options_.gizmoMode,
                    static_cast<float>(event->position().x()),
                    static_cast<float>(event->position().y()),
                    static_cast<float>(std::max(1, width())),
                    static_cast<float>(std::max(1, height())));
            }
            hoveredGizmoAxis_ = hover;
            options_.highlightedAxis = hover;
            setCursor(hover != GizmoAxis::None ? Qt::SizeAllCursor : Qt::ArrowCursor);
        } else {
            hoveredGizmoAxis_ = GizmoAxis::None;
            options_.highlightedAxis = GizmoAxis::None;
            setCursor(Qt::ArrowCursor);
        }
    }
}

void DX12ViewportWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (inputSystem_) {
        if (event->button() == Qt::LeftButton) inputSystem_->FeedMouseButton(MouseButton::Left, false);
        else if (event->button() == Qt::RightButton) inputSystem_->FeedMouseButton(MouseButton::Right, false);
        else if (event->button() == Qt::MiddleButton) inputSystem_->FeedMouseButton(MouseButton::Middle, false);
    }
    if (event->button() == Qt::LeftButton) {
        if (sculptDragging_) {
            sculptDragging_ = false;
            return;
        }
        if (splinePointDragging_) {
            splinePointDragging_ = false;
            activeGizmoAxis_ = GizmoAxis::None;
            options_.highlightedAxis = hoveredGizmoAxis_;
            setCursor(hoveredGizmoAxis_ != GizmoAxis::None ? Qt::SizeAllCursor : Qt::ArrowCursor);
            return;
        }
        if (gizmoDragging_) {
            gizmoDragging_ = false;
            activeGizmoAxis_ = GizmoAxis::None;
            options_.highlightedAxis = hoveredGizmoAxis_;
            setCursor(hoveredGizmoAxis_ != GizmoAxis::None ? Qt::SizeAllCursor : Qt::ArrowCursor);
            return;
        }
        if (leftDragging_ && scene_) {
            const QPoint releasePos = event->position().toPoint();
            const QPoint move = releasePos - leftPressPos_;
            if (move.manhattanLength() <= 4) {
                const uint32_t picked = camera_.PickEntity(
                    *scene_,
                    static_cast<float>(event->position().x()),
                    static_cast<float>(event->position().y()),
                    static_cast<float>(std::max(1, width())),
                    static_cast<float>(std::max(1, height())));
                emit entityPicked(picked);
            }
        }
        leftDragging_ = false;
        orbitActive_ = false;
    } else if (event->button() == Qt::RightButton) {
        if (rightDragging_) {
            const QPoint move = event->position().toPoint() - rightPressPos_;
            if (move.manhattanLength() <= 4) {
                emit contextMenuRequested(event->globalPosition().toPoint());
            }
        }
        rightDragging_ = false;
    } else if (event->button() == Qt::MiddleButton) {
        middleDragging_ = false;
    }
}

void DX12ViewportWindow::wheelEvent(QWheelEvent* event) {
    const float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
    if (std::fabs(steps) > 0.001f) {
        if (inputSystem_) inputSystem_->FeedMouseWheel(steps);
        if (!playCameraActive_) {
            if (rightDragging_) {
                SetMoveSpeed(moveSpeed_ * std::pow(1.20f, steps));
            } else {
                camera_.Zoom(steps);
            }
        }
    }
}

void DX12ViewportWindow::keyPressEvent(QKeyEvent* event) {
    if (!event->isAutoRepeat()) {
        pressedKeys_.insert(event->key());
        if (inputSystem_) {
            const KeyCode kc = QtKeyToPiKey(event->key());
            if (kc != KeyCode::Unknown) inputSystem_->FeedKey(kc, true);
        }
    }
    if (event->key() == Qt::Key_F && !playCameraActive_) {
        if (event->modifiers().testFlag(Qt::ShiftModifier)) {
            if (selectedEntityId_ != 0) {
                SetLockedEntityId(lockedEntityId_ == selectedEntityId_ ? 0 : selectedEntityId_);
            } else {
                SetLockedEntityId(0);
            }
        } else {
            FocusOnSelected();
        }
    } else if (event->key() == Qt::Key_Home) {
        ResetCamera();
    } else if (event->key() == Qt::Key_Delete) {
        if (scene_ && selectedSplinePoint_ >= 0) {
            if (Entity* entity = scene_->FindEntity(selectedEntityId_);
                entity && entity->spline.enabled && entity->spline.points.size() > 2 &&
                static_cast<size_t>(selectedSplinePoint_) < entity->spline.points.size()) {
                const int rmIdx = selectedSplinePoint_;
                emit gizmoEditStarted();
                entity->spline.points.erase(entity->spline.points.begin() + rmIdx);
                SetSelectedSplinePoint(std::min(rmIdx, static_cast<int>(entity->spline.points.size()) - 1));
                emit splinePointDeleted(entity->id, selectedSplinePoint_);
                return;
            }
        }
        emit deleteSelectedRequested();
    } else if (event->key() == Qt::Key_1) {
        SetGizmoMode(GizmoMode::Translate);
    } else if (event->key() == Qt::Key_2) {
        SetGizmoMode(GizmoMode::Rotate);
    } else if (event->key() == Qt::Key_3) {
        SetGizmoMode(GizmoMode::Scale);
    } else if (event->key() == Qt::Key_Apostrophe) {
        SetShowAiDebug(!ShowAiDebug());
    }
}

void DX12ViewportWindow::keyReleaseEvent(QKeyEvent* event) {
    if (!event->isAutoRepeat()) {
        pressedKeys_.remove(event->key());
        if (inputSystem_) {
            const KeyCode kc = QtKeyToPiKey(event->key());
            if (kc != KeyCode::Unknown) inputSystem_->FeedKey(kc, false);
        }
    }
}

void DX12ViewportWindow::focusOutEvent(QFocusEvent* event) {
    Q_UNUSED(event);
    pressedKeys_.clear();
    if (inputSystem_) {
        inputSystem_->ClearKeyboardAndMouse();
    }
}

void DX12ViewportWindow::ProcessKeyboardMovement(float dtSec) {
    if (playCameraActive_) {
        return;
    }
    if (QApplication::activeModalWidget() != nullptr) {
        return;
    }
    if (!IsOurProcessForeground()) {
        return;
    }
    if (IsTextInputFocused() && !rightDragging_) {
        return;
    }

    auto isKeyDown = [this](int qtKey, int vk) -> bool {
        if (pressedKeys_.contains(qtKey)) return true;
#ifdef _WIN32
        if (vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0) return true;
#else
        (void)vk;
#endif
        return false;
    };

#ifdef _WIN32
    const bool ctrlDown  = isKeyDown(Qt::Key_Control, VK_CONTROL);
    const bool altDown   = isKeyDown(Qt::Key_Alt, VK_MENU);
    const bool shiftDown = isKeyDown(Qt::Key_Shift, VK_SHIFT);
#else
    const bool ctrlDown  = isKeyDown(Qt::Key_Control, 0);
    const bool altDown   = isKeyDown(Qt::Key_Alt, 0);
    const bool shiftDown = isKeyDown(Qt::Key_Shift, 0);
#endif
    if ((ctrlDown || altDown) && !rightDragging_) {
        return;
    }

    float mult = 1.0f;
    if (shiftDown) mult = 3.0f;
    else if (ctrlDown) mult = 0.35f;
    const float speed = moveSpeed_ * mult * dtSec;
    float fwd = 0.0f;
    float right = 0.0f;
    float up = 0.0f;

#ifdef _WIN32
    if (isKeyDown(Qt::Key_W, 'W')) fwd += speed;
    if (isKeyDown(Qt::Key_S, 'S')) fwd -= speed;
    if (isKeyDown(Qt::Key_D, 'D')) right += speed;
    if (isKeyDown(Qt::Key_A, 'A')) right -= speed;
    if (isKeyDown(Qt::Key_E, 'E') || ((!IsButtonFocused() || rightDragging_) && isKeyDown(Qt::Key_Space, VK_SPACE))) up += speed;
    if (isKeyDown(Qt::Key_Q, 'Q') || isKeyDown(Qt::Key_C, 'C')) up -= speed;
    if (rightDragging_ || !IsListOrTreeFocused()) {
        if (isKeyDown(Qt::Key_Up, VK_UP)) fwd += speed;
        if (isKeyDown(Qt::Key_Down, VK_DOWN)) fwd -= speed;
        if (isKeyDown(Qt::Key_Right, VK_RIGHT)) right += speed;
        if (isKeyDown(Qt::Key_Left, VK_LEFT)) right -= speed;
    }
#else
    if (isKeyDown(Qt::Key_W, 0)) fwd += speed;
    if (isKeyDown(Qt::Key_S, 0)) fwd -= speed;
    if (isKeyDown(Qt::Key_D, 0)) right += speed;
    if (isKeyDown(Qt::Key_A, 0)) right -= speed;
    if (isKeyDown(Qt::Key_E, 0) || ((!IsButtonFocused() || rightDragging_) && isKeyDown(Qt::Key_Space, 0))) up += speed;
    if (isKeyDown(Qt::Key_Q, 0) || isKeyDown(Qt::Key_C, 0)) up -= speed;
    if (rightDragging_ || !IsListOrTreeFocused()) {
        if (isKeyDown(Qt::Key_Up, 0)) fwd += speed;
        if (isKeyDown(Qt::Key_Down, 0)) fwd -= speed;
        if (isKeyDown(Qt::Key_Right, 0)) right += speed;
        if (isKeyDown(Qt::Key_Left, 0)) right -= speed;
    }
#endif

    if (fwd != 0.0f || right != 0.0f || up != 0.0f) {
        camera_.MoveLocal(fwd, right, up);
    }
}

void DX12ViewportWindow::OnRenderTick() {
    if (shuttingDown_ || !isExposed() || !scene_) {
        return;
    }
    if (!EnsureInitialized()) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    float dtSec = 0.016f;
    if (hasLastTick_) {
        dtSec = std::clamp(std::chrono::duration<float>(now - lastTickTime_).count(), 0.001f, 0.1f);
    }
    lastTickTime_ = now;
    hasLastTick_ = true;

    ProcessKeyboardMovement(dtSec);
    emit frameStepped(dtSec);
    if (!playCameraActive_ && lockedEntityId_ != 0 && scene_) {
        if (scene_->FindEntity(lockedEntityId_)) {
            camera_.LookAtPoint(scene_->ComputeWorldTransform(lockedEntityId_).position);
        } else {
            SetLockedEntityId(0);
        }
    }
    camera_.StepShake(dtSec);
    if (renderer_) renderer_->RenderFrame(*scene_, camera_, selectedEntityId_, options_);
}

} // namespace Pi
