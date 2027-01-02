#include "Editor/AssetPlacementDialog.hpp"
#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/MovieMakerDialog.hpp"
#include "Editor/TerrainSculptDialog.hpp"
#include "Editor/TimelineWidget.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/EnvironmentScatter.hpp"
#include "Core/IRenderer.hpp"
#include "Core/Mesh.hpp"
#include "Core/ModelImporter.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

namespace Pi {

void MainWindow::CreateViewportForBackend(GraphicsBackend backend) {
    const bool hadPrev = (viewportWindow_ != nullptr);
    Camera savedCam;
    bool showGrid = true, showBounds = true, showColliders = false, showHud = true, showGizmo = true, showAi = false;
    GizmoMode gizmoMode = GizmoMode::Translate;
    float moveSpeed = 12.0f;
    uint32_t lockedId = 0;
    const uint32_t selId = selectedEntityId_;
    if (hadPrev) {
        savedCam = viewportWindow_->GetCamera();
        showGrid = viewportWindow_->ShowGrid();
        showBounds = viewportWindow_->ShowSelectionBounds();
        showColliders = viewportWindow_->ShowPhysicsColliders();
        showHud = viewportWindow_->ShowHud();
        showGizmo = viewportWindow_->ShowTransformGizmo();
        showAi = viewportWindow_->ShowAiDebug();
        gizmoMode = viewportWindow_->GetGizmoMode();
        moveSpeed = viewportWindow_->MoveSpeed();
        lockedId = viewportWindow_->LockedEntityId();
        viewportWindow_->ShutdownRenderer();
    }

    activeBackend_ = backend;
    auto* newVp = new DX12ViewportWindow(&scene_, backend);
    newVp->SetInputSystem(&inputSystem_);
    if (hadPrev) {
        newVp->GetCameraMutable() = savedCam;
        newVp->SetSelectedEntityId(selId);
        newVp->SetShowGrid(showGrid);
        newVp->SetShowSelectionBounds(showBounds);
        newVp->SetShowPhysicsColliders(showColliders);
        newVp->SetShowHud(showHud);
        newVp->SetShowTransformGizmo(showGizmo);
        newVp->SetShowAiDebug(showAi);
        newVp->SetGizmoMode(gizmoMode);
        newVp->SetMoveSpeed(moveSpeed);
        if (lockedId != 0) newVp->SetLockedEntityId(lockedId);
    }

    viewportWindow_ = newVp;
    viewportContainer_ = QWidget::createWindowContainer(viewportWindow_, this);
    viewportContainer_->setFocusPolicy(Qt::StrongFocus);
    viewportContainer_->setMinimumSize(400, 260);

    // UE5.6+ opaque embedded viewport header bar
    auto* host = new QWidget(this);
    auto* hostLay = new QVBoxLayout(host);
    hostLay->setContentsMargins(0, 0, 0, 0);
    hostLay->setSpacing(0);

    auto* vpBar = new QWidget(host);
    vpBar->setObjectName("UeViewportBar");
    vpBar->setFixedHeight(32);
    vpBar->setStyleSheet(
        "QWidget#UeViewportBar { background: #141515; border-bottom: 1px solid #26282a; }"
        "QToolButton, QPushButton { background: #1a1a1a; color: #dce0e8; border: 1px solid #26282a; border-radius: 4px; padding: 2px 8px; font-size: 11.5px; font-weight: 500; height: 22px; }"
        "QToolButton:hover, QPushButton:hover { background: #26282c; }"
        "QToolButton:checked, QPushButton:checked { background: #3975d6; border-color: #3975d6; color: #fff; }"
        "QComboBox { background: #1a1a1a; color: #dce0e8; border: 1px solid #26282a; border-radius: 4px; padding: 1px 8px; font-size: 11.5px; height: 22px; }"
        "QComboBox QAbstractItemView { background: #1a1a1a; color: #eef0f3; selection-background-color: #3975d6; }");
    auto* vbLay = new QHBoxLayout(vpBar);
    vbLay->setContentsMargins(8, 3, 8, 3);
    vbLay->setSpacing(6);

    auto* quickAddBtn = new QPushButton(MaterialIcons::Get("add", QColor("#dce0e8"), 14), " Add");
    auto* quickAddMenu = new QMenu(quickAddBtn);
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Cube"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cube); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Sphere"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Sphere); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Cylinder"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cylinder); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Capsule"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Capsule); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("layers", QColor("#93c5fd"), 15), "Plane"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Plane); });
    quickAddMenu->addSeparator();
    connect(quickAddMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), 15), "Camera"), &QAction::triggered, this, &MainWindow::OnAddCameraEntity);
    connect(quickAddMenu->addAction(MaterialIcons::Get("light_mode", QColor("#fbbf24"), 15), "Point Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Point); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("insert_photo", QColor("#4ade80"), 15), "Sprite 3D"), &QAction::triggered, this, &MainWindow::OnAddSpriteEntity);
    connect(quickAddMenu->addAction(MaterialIcons::Get("volume_up", QColor("#c084fc"), 15), "Audio Source"), &QAction::triggered, this, &MainWindow::OnAddAudioSourceEntity);
    connect(quickAddMenu->addAction(MaterialIcons::Get("auto_awesome", QColor("#fb923c"), 15), "Parci Emitter"), &QAction::triggered, this, &MainWindow::OnAddParciEmitterEntity);
    quickAddBtn->setMenu(quickAddMenu);
    vbLay->addWidget(quickAddBtn);

    vpViewModeCombo_ = new QComboBox(vpBar);
    vpViewModeCombo_->addItem("Lit", static_cast<int>(ViewportViewMode::Lit));
    vpViewModeCombo_->addItem("Unlit", static_cast<int>(ViewportViewMode::Unlit));
    vpViewModeCombo_->addItem("Wireframe", static_cast<int>(ViewportViewMode::Wireframe));
    vpViewModeCombo_->addItem("Normals", static_cast<int>(ViewportViewMode::Normals));
    vpViewModeCombo_->setToolTip("Viewport Shading / View Mode");
    connect(vpViewModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (viewportWindow_) {
            viewportWindow_->SetViewMode(static_cast<ViewportViewMode>(vpViewModeCombo_->currentData().toInt()));
        }
    });
    vbLay->addWidget(vpViewModeCombo_);

    auto* camPresetCombo = new QComboBox(vpBar);
    camPresetCombo->addItems({"Perspective", "Top", "Front", "Right", "Focus"});
    camPresetCombo->setToolTip("Camera View Preset");
    connect(camPresetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, camPresetCombo](int idx) {
        if (!viewportWindow_) return;
        if (idx == 0) viewportWindow_->ResetCamera();
        else if (idx == 1) viewportWindow_->SetCameraPose({0.0f, 22.0f, 0.1f}, {0.0f, 0.0f, 0.0f});
        else if (idx == 2) viewportWindow_->SetCameraPose({0.0f, 3.0f, 18.0f}, {0.0f, 1.0f, 0.0f});
        else if (idx == 3) viewportWindow_->SetCameraPose({18.0f, 3.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
        else if (idx == 4) {
            viewportWindow_->FocusOnSelected();
            camPresetCombo->blockSignals(true);
            camPresetCombo->setCurrentIndex(0);
            camPresetCombo->blockSignals(false);
        }
    });
    vbLay->addWidget(camPresetCombo);

    auto* showBtn = new QPushButton(MaterialIcons::Get("visibility", QColor("#dce0e8"), 14), " Show");
    auto* showMenu = new QMenu(showBtn);
    auto addShowToggle = [this, showMenu](const char* label, bool init, std::function<void(bool)> fn) {
        QAction* a = showMenu->addAction(label);
        a->setCheckable(true);
        a->setChecked(init);
        connect(a, &QAction::toggled, this, std::move(fn));
    };
    addShowToggle("Grid", viewportWindow_->ShowGrid(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowGrid(v); });
    addShowToggle("Selection Bounds", viewportWindow_->ShowSelectionBounds(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowSelectionBounds(v); });
    addShowToggle("Physics Colliders", viewportWindow_->ShowPhysicsColliders(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowPhysicsColliders(v); });
    addShowToggle("HUD Overlay", viewportWindow_->ShowHud(), [this](bool v) {
        if (viewportWindow_) viewportWindow_->SetShowHud(v);
        if (toggleHudAction_) {
            const bool blocked = toggleHudAction_->blockSignals(true);
            toggleHudAction_->setChecked(v);
            toggleHudAction_->blockSignals(blocked);
        }
    });
    addShowToggle("AI Debug", viewportWindow_->ShowAiDebug(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowAiDebug(v); });
    showBtn->setMenu(showMenu);
    vbLay->addWidget(showBtn);

    auto* snapSep = new QFrame(vpBar);
    snapSep->setFrameShape(QFrame::VLine);
    snapSep->setStyleSheet("color: #26282a; background: #26282a; max-width: 1px; margin: 2px 2px;");
    vbLay->addWidget(snapSep);

    vpRotSnapCombo_ = new QComboBox(vpBar);
    vpRotSnapCombo_->addItem("15°", 15.0);
    vpRotSnapCombo_->addItem("30°", 30.0);
    vpRotSnapCombo_->addItem("45°", 45.0);
    vpRotSnapCombo_->addItem("90°", 90.0);
    vpRotSnapCombo_->setCurrentIndex(0);
    vpRotSnapCombo_->setToolTip("Rotation Snap Angle");
    connect(vpRotSnapCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!viewportWindow_) return;
        GizmoSnapSettings s = viewportWindow_->GetGizmoSnap();
        s.rotateStepDeg = static_cast<float>(vpRotSnapCombo_->currentData().toDouble());
        viewportWindow_->SetGizmoSnap(s);
    });
    vbLay->addWidget(vpRotSnapCombo_);

    vpScaleSnapCombo_ = new QComboBox(vpBar);
    vpScaleSnapCombo_->addItem("0.1x", 0.10);
    vpScaleSnapCombo_->addItem("0.25x", 0.25);
    vpScaleSnapCombo_->addItem("0.5x", 0.50);
    vpScaleSnapCombo_->addItem("1.0x", 1.00);
    vpScaleSnapCombo_->setCurrentIndex(1);
    vpScaleSnapCombo_->setToolTip("Scale Snap Increment");
    connect(vpScaleSnapCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!viewportWindow_) return;
        GizmoSnapSettings s = viewportWindow_->GetGizmoSnap();
        s.scaleStep = static_cast<float>(vpScaleSnapCombo_->currentData().toDouble());
        viewportWindow_->SetGizmoSnap(s);
    });
    vbLay->addWidget(vpScaleSnapCombo_);

    vbLay->addStretch(1);

    vpScalabilityCombo_ = new QComboBox(vpBar);
    for (int i = 0; i < 5; ++i) {
        vpScalabilityCombo_->addItem(ConsoleVars::ScalabilityPresetName(i), i);
    }
    vpScalabilityCombo_->setCurrentIndex(std::clamp(ConsoleVars::Instance().GetInt("r.scalability", 2), 0, 4));
    vpScalabilityCombo_->setToolTip("Engine Scalability Quality Preset");
    connect(vpScalabilityCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        std::string msg;
        ConsoleVars::Instance().ApplyScalabilityPreset(idx, &msg);
        if (!msg.empty()) Logger::Instance().Info(msg);
        UpdateScalabilityChecks();
    });
    vbLay->addWidget(vpScalabilityCombo_);

    vpMaximizeBtn_ = new QPushButton(MaterialIcons::Get("open_with", QColor("#dce0e8"), 13), " Maximize");
    vpMaximizeBtn_->setCheckable(true);
    vpMaximizeBtn_->setToolTip("Maximize Viewport (Ctrl+Shift+F)");
    connect(vpMaximizeBtn_, &QPushButton::clicked, this, &MainWindow::ToggleMaximizeViewport);
    vbLay->addWidget(vpMaximizeBtn_);

    hostLay->addWidget(vpBar);
    hostLay->addWidget(viewportContainer_, 1);
    viewportHost_ = host;
    setCentralWidget(viewportHost_);
    if (filmRailWidget_) {
        filmRailWidget_->SetViewport(viewportWindow_);
    }

    connect(viewportWindow_, &DX12ViewportWindow::frameStepped, this, &MainWindow::OnFrameStepped);
    connect(viewportWindow_, &DX12ViewportWindow::entityPicked, this, &MainWindow::OnViewportEntityPicked);
    connect(viewportWindow_, &DX12ViewportWindow::contextMenuRequested, this, [this](const QPoint& globalPos) {
        ShowEntityContextMenu(globalPos, selectedEntityId_ != 0);
    });
    connect(viewportWindow_, &DX12ViewportWindow::deleteSelectedRequested, this, &MainWindow::OnDeleteSelected);
    connect(viewportWindow_, &DX12ViewportWindow::gizmoEditStarted, this, [this]() {
        PushUndoSnapshot();
    });
    connect(viewportWindow_, &DX12ViewportWindow::entityTransformChanged, this, [this](uint32_t id) {
        if (id == selectedEntityId_) RefreshEntityTransformReadout();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointSelected, this, [this](uint32_t, int) {
        if (filmRailWidget_) filmRailWidget_->SyncFromScene();
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointMoved, this, [this](uint32_t, int) {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointAdded, this, [this](uint32_t, int) {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        if (filmRailWidget_) filmRailWidget_->SyncFromScene();
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointDeleted, this, [this](uint32_t, int) {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        if (filmRailWidget_) filmRailWidget_->SyncFromScene();
    });
    connect(viewportWindow_, &DX12ViewportWindow::gizmoModeChanged, this, [this](GizmoMode mode) {
        if (gizmoMoveAction_) gizmoMoveAction_->setChecked(mode == GizmoMode::Translate);
        if (gizmoRotateAction_) gizmoRotateAction_->setChecked(mode == GizmoMode::Rotate);
        if (gizmoScaleAction_) gizmoScaleAction_->setChecked(mode == GizmoMode::Scale);
    });
    connect(viewportWindow_, &DX12ViewportWindow::moveSpeedChanged, this, [this](float spd) {
        if (camSpeedSpin_) {
            camSpeedSpin_->blockSignals(true);
            camSpeedSpin_->setValue(spd);
            camSpeedSpin_->blockSignals(false);
        }
    });
    connect(viewportWindow_, &DX12ViewportWindow::cameraLockChanged, this, [this](uint32_t lockedId) {
        if (lockCamAction_) {
            lockCamAction_->setChecked(lockedId != 0);
        }
        UpdateHudOverlayText();
    });
    connect(viewportWindow_, &DX12ViewportWindow::viewportSculptClick, this, [this](float mx, float my, float vw, float vh, bool /*isDrag*/) {
        if (!terrainSculptDialog_ || !viewportWindow_) return;
        std::array<float, 3> rayO{}, rayD{}, hitPos{};
        TransformGizmo::ScreenToRay(viewportWindow_->GetCamera(), mx, my, vw, vh, rayO, rayD);
        const std::string hm = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
        if (hm.empty()) {
            terrainSculptDialog_->SetStatusText("No active terrain heightmap found in this scene.");
            return;
        }
        const float halfExt = std::max(4.0f, lastTerrainHalfExtent_);
        const float minY = scene_.Lighting().grassMinY;
        const float maxY = std::max(minY + 1.0f, lastTerrainMaxHeight_);
        if (!TerrainSculptor::RaycastHeightmap(hm, halfExt, minY, maxY, rayO, rayD, hitPos)) {
            terrainSculptDialog_->SetStatusText("Click missed terrain bounds.");
            return;
        }
        SculptStroke st;
        st.mode = terrainSculptDialog_->BrushMode();
        st.worldX = hitPos[0];
        st.worldZ = hitPos[2];
        st.radius = terrainSculptDialog_->BrushRadius();
        st.strength = terrainSculptDialog_->BrushStrength();
        std::string entName, objP, hmP, err;
        if (SculptActiveTerrain(st, 0, entName, objP, hmP, err)) {
            terrainSculptDialog_->SetStatusText(QString("Sculpted %1 at (%2, %3) y=%4")
                .arg(QString::fromStdString(entName))
                .arg(hitPos[0], 0, 'f', 1).arg(hitPos[2], 0, 'f', 1).arg(hitPos[1], 0, 'f', 1));
        } else {
            terrainSculptDialog_->SetStatusText(QString("Error: %1").arg(QString::fromStdString(err)));
        }
    });
    connect(viewportWindow_, &DX12ViewportWindow::rendererReady, this, &MainWindow::OnRendererReady);
    connect(viewportWindow_, &DX12ViewportWindow::viewportPlaceClick, this, [this](float mx, float my, float vw, float vh) {
        if (!assetPlacementDialog_ || !viewportWindow_ || simState_ != SimulationState::Edit) return;
        std::array<float, 3> rayO{}, rayD{}, hitPos{};
        TransformGizmo::ScreenToRay(viewportWindow_->GetCamera(), mx, my, vw, vh, rayO, rayD);
        bool hit = false;
        const std::string hm = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
        if (!hm.empty()) {
            const float halfExt = std::max(4.0f, lastTerrainHalfExtent_);
            const float minY = scene_.Lighting().grassMinY;
            const float maxY = std::max(minY + 1.0f, lastTerrainMaxHeight_);
            hit = TerrainSculptor::RaycastHeightmap(hm, halfExt, minY, maxY, rayO, rayD, hitPos);
        }
        if (!hit && std::fabs(rayD[1]) > 1e-4f) {
            const float t = -rayO[1] / rayD[1];
            if (t > 0.2f && t < 500.0f) {
                hitPos = {rayO[0] + rayD[0] * t, 0.0f, rayO[2] + rayD[2] * t};
                hit = true;
            }
        }
        if (!hit) {
            assetPlacementDialog_->SetStatusText("Click missed terrain and ground plane.");
            return;
        }
        const float sLo = std::min(assetPlacementDialog_->ScaleMin(), assetPlacementDialog_->ScaleMax());
        const float sHi = std::max(assetPlacementDialog_->ScaleMin(), assetPlacementDialog_->ScaleMax());
        const float rand01a = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
        const float rand01b = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
        const float sc = sLo + (sHi - sLo) * rand01a;
        const float yaw = assetPlacementDialog_->RandomYaw() ? (rand01b * 360.0f) : 0.0f;
        const auto kind = assetPlacementDialog_->AssetKind();

        PushUndoSnapshot("Place Asset");
        uint32_t placedId = 0;
        std::string placedName;
        const QString outDir = !currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
            : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
        QDir().mkpath(outDir);

        if (kind == PlacementAssetKind::PineTree || kind == PlacementAssetKind::Rock) {
            ScatterParams sp;
            sp.groupName = "TempPlacement";
            sp.preset = (kind == PlacementAssetKind::PineTree) ? ScatterPreset::PineTrees : ScatterPreset::Rocks;
            sp.outputDir = outDir.toStdString();
            sp.count = 1;
            sp.scaleMin = sc;
            sp.scaleMax = sc;
            sp.areaHalfExtent = 0.01f;
            sp.maxSlope = 99.0f;
            sp.minHeightNorm = 0.0f;
            sp.maxHeightNorm = 1.0f;
            sp.baseY = hitPos[1];
            sp.seed = static_cast<uint32_t>(std::rand());
            ScatterResult sr;
            std::string err;
            if (EnvironmentScatter::ScatterOnScene(scene_, sp, sr, err) && sr.groupEntityId != 0) {
                const auto children = scene_.GetChildren(sr.groupEntityId);
                if (!children.empty()) {
                    placedId = children.front();
                    if (Entity* pe = scene_.FindEntity(placedId)) {
                        scene_.SetParent(placedId, 0);
                        pe->transform.position = hitPos;
                        pe->transform.rotationDeg[1] = yaw;
                        pe->transform.scale = {sc, sc, sc};
                        placedName = pe->name;
                    }
                }
                scene_.DeleteEntity(sr.groupEntityId);
            }
        } else if (kind == PlacementAssetKind::CustomPath) {
            const QString cp = assetPlacementDialog_->CustomPath();
            if (!cp.isEmpty() && QFileInfo::exists(cp)) {
                std::string err;
                if (cp.endsWith(".piprefab", Qt::CaseInsensitive)) {
                    if (SceneSerializer::SpawnPrefab(scene_, cp.toStdString(), hitPos, placedId, err)) {
                        if (Entity* pe = scene_.FindEntity(placedId)) {
                            pe->transform.rotationDeg[1] = yaw;
                            pe->transform.scale = {sc, sc, sc};
                            placedName = pe->name;
                        }
                    }
                } else {
                    Entity& e = scene_.CreateEntity(QFileInfo(cp).completeBaseName().toStdString(), PrimitiveType::CustomMesh);
                    e.meshPath = cp.toStdString();
                    e.transform.position = hitPos;
                    e.transform.rotationDeg[1] = yaw;
                    e.transform.scale = {sc, sc, sc};
                    placedId = e.id;
                    placedName = e.name;
                }
            }
        } else {
            PrimitiveType pt = PrimitiveType::Cube;
            if (kind == PlacementAssetKind::Sphere) pt = PrimitiveType::Sphere;
            else if (kind == PlacementAssetKind::Cylinder) pt = PrimitiveType::Cylinder;
            Entity& e = scene_.CreateEntity(PrimitiveTypeName(pt), pt);
            e.transform.position = {hitPos[0], hitPos[1] + 0.5f * sc, hitPos[2]};
            e.transform.rotationDeg[1] = yaw;
            e.transform.scale = {sc, sc, sc};
            placedId = e.id;
            placedName = e.name;
        }
        if (placedId != 0) {
            MarkDirty(true);
            RebuildHierarchy();
            SelectEntity(placedId, false);
            assetPlacementDialog_->SetStatusText(QString("Placed %1 at (%2, %3, %4)")
                .arg(QString::fromStdString(placedName))
                .arg(hitPos[0], 0, 'f', 1).arg(hitPos[1], 0, 'f', 1).arg(hitPos[2], 0, 'f', 1));
        } else {
            assetPlacementDialog_->SetStatusText("Failed to place asset (check path or scene).");
        }
    });
}

void MainWindow::UpdateBackendMenuChecks() {
    static constexpr GraphicsBackend kOrder[5]{
        GraphicsBackend::DX12, GraphicsBackend::DX11, GraphicsBackend::Vulkan,
        GraphicsBackend::OpenGL, GraphicsBackend::Metal
    };
    for (int i = 0; i < 5; ++i) {
        if (backendActions_[i]) {
            const bool blk = backendActions_[i]->blockSignals(true);
            backendActions_[i]->setChecked(kOrder[i] == activeBackend_);
            backendActions_[i]->blockSignals(blk);
        }
    }
}

bool MainWindow::SwitchGraphicsBackend(GraphicsBackend backend, std::string& outError) {
    if (!IsGraphicsBackendAvailableOnHost(backend)) {
        outError = std::string(GraphicsBackendName(backend)) + " is not available on this OS/build.";
        UpdateBackendMenuChecks();
        return false;
    }
    if (backend == activeBackend_ && viewportWindow_ && viewportWindow_->IsRendererInitialized()) {
        return true;
    }
    const GraphicsBackend prev = activeBackend_;
    const uint32_t w = viewportWindow_ ? static_cast<uint32_t>(std::max(320, viewportWindow_->width())) : 830u;
    const uint32_t h = viewportWindow_ ? static_cast<uint32_t>(std::max(200, viewportWindow_->height())) : 492u;

    CreateViewportForBackend(backend);
    QApplication::processEvents();
    const bool ok = viewportWindow_->PreInitialize(w, h);
    if (!ok) {
        outError = std::string("Failed to initialize ") + GraphicsBackendName(backend) + ". Falling back to " + GraphicsBackendName(prev) + ".";
        Logger::Instance().Error(outError);
        CreateViewportForBackend(prev);
        QApplication::processEvents();
        viewportWindow_->PreInitialize(w, h);
        UpdateBackendMenuChecks();
        OnRefreshStatusBar();
        return false;
    }
    UpdateBackendMenuChecks();
    UpdateHudOverlayText();
    OnRefreshStatusBar();
    Logger::Instance().Info(std::string("Switched graphics backend to ") + GraphicsBackendName(backend));
    return true;
}

uint32_t MainWindow::CreateEntityFromImportedModel(
    const ImportedModelInfo& info,
    const std::shared_ptr<const MeshData>& loaded,
    const std::string& customName,
    const std::optional<std::array<float, 3>>& customPos,
    const std::optional<std::array<float, 3>>& customScale) {
    PushUndoSnapshot("Import 3D Model");
    const std::string name = !customName.empty()
        ? customName
        : (!info.displayName.empty() ? info.displayName : "Model");

    uint32_t rootId = 0;
    std::array<float, 3> spawnPos{0.0f, 1.0f, 0.0f};
    std::array<float, 3> spawnScale{1.0f, 1.0f, 1.0f};
    if (customScale) {
        spawnScale = *customScale;
    }
    if (customPos) {
        spawnPos = *customPos;
    } else if (loaded && !loaded->vertices.empty()) {
        float minY = loaded->vertices[0].position[1];
        for (const auto& v : loaded->vertices) {
            if (v.position[1] < minY) minY = v.position[1];
        }
        spawnPos = {0.0f, std::max(0.0f, -minY * spawnScale[1]), 0.0f};
    }

    if (info.subParts.size() > 1) {
        Entity& group = scene_.CreateEntity(name, PrimitiveType::Empty);
        rootId = group.id;
        group.transform.position = spawnPos;
        group.transform.scale = spawnScale;
        for (const ImportedSubPart& sp : info.subParts) {
            const std::string partName = !sp.name.empty() ? sp.name : (name + "_Part");
            Entity& child = scene_.CreateEntity(partName, PrimitiveType::CustomMesh);
            child.meshPath = sp.meshPath;
            if (!sp.albedoPath.empty())    child.material.texturePath = sp.albedoPath;
            if (!sp.normalPath.empty())    child.material.normalMapPath = sp.normalPath;
            if (!sp.roughnessPath.empty()) child.material.roughnessMapPath = sp.roughnessPath;
            if (!sp.aoPath.empty())        child.material.aoMapPath = sp.aoPath;
            if (sp.hasMaterialValues || !sp.albedoPath.empty()) {
                child.material.baseColor = sp.baseColor;
                child.material.roughness = sp.roughness;
                child.material.metallic = sp.metallic;
            }
            child.transform.position = {0.0f, 0.0f, 0.0f};
            child.transform.scale = {1.0f, 1.0f, 1.0f};
            child.physics.enabled = true;
            child.physics.motionType = PhysicsMotionType::Static;
            scene_.SetParent(child.id, rootId);
        }
    } else {
        Entity& created = scene_.CreateEntity(name, PrimitiveType::CustomMesh);
        rootId = created.id;
        created.meshPath = info.modelPath;
        if (!info.albedoPath.empty())    created.material.texturePath = info.albedoPath;
        if (!info.normalPath.empty())    created.material.normalMapPath = info.normalPath;
        if (!info.roughnessPath.empty()) created.material.roughnessMapPath = info.roughnessPath;
        if (!info.aoPath.empty())        created.material.aoMapPath = info.aoPath;
        if (info.hasMaterialValues || !info.albedoPath.empty()) {
            created.material.baseColor = info.baseColor;
            created.material.roughness = info.roughness;
            created.material.metallic = info.metallic;
        }
        created.transform.position = spawnPos;
        created.transform.scale = spawnScale;
        created.physics.enabled = true;
        created.physics.motionType = PhysicsMotionType::Dynamic;
    }

    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(rootId, true);
    if (!info.extractedDir.empty() && filePanel_) {
        filePanel_->Refresh();
    }
    if (viewportWindow_) viewportWindow_->RequestRender();

    std::string texSummary;
    if (!info.albedoPath.empty()) texSummary += " albedo";
    if (!info.normalPath.empty()) texSummary += " normal";
    if (!info.roughnessPath.empty()) texSummary += " roughness";
    if (!info.aoPath.empty()) texSummary += " ao";
    Logger::Instance().Info(
        "Imported model '" + name + "' from " + info.modelPath +
        (info.subParts.size() > 1 ? (" (" + std::to_string(info.subParts.size()) + " material parts)") : "") +
        (info.extractedFileCount > 0 ? (" (extracted " + std::to_string(info.extractedFileCount) + " files)") : "") +
        " (" + std::to_string(loaded ? loaded->vertices.size() : 0) + " verts, " +
        std::to_string(loaded ? loaded->indices.size() / 3 : 0) + " tris" +
        (texSummary.empty() ? "" : ("; textures:" + texSummary)) + ")");
    return rootId;
}


} // namespace Pi
