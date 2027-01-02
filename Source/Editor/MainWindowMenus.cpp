#include "Editor/CustomTitleBar.hpp"
#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/MovieMakerDialog.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/Scene.hpp"
#include "Core/TransformGizmo.hpp"
#include "Core/UsdLoader.hpp"

#include <QAction>
#include <QActionGroup>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>

namespace Pi {

namespace {

QIcon MakeMaterialPlayIcon(const QColor& color) {
    return MaterialIcons::Get("play_arrow", color, 26);
}

QIcon MakeMaterialStopIcon(const QColor& color) {
    return MaterialIcons::Get("stop", color, 26);
}

QIcon MakeMaterialPauseIcon(const QColor& color) {
    return MaterialIcons::Get("pause", color, 24);
}

} // namespace

void MainWindow::BuildActionsAndMenus() {
    QMenuBar* mb = titleBar_ ? titleBar_->MenuBar() : menuBar();

    // File Menu
    QMenu* fileMenu = mb->addMenu("File");

    QAction* newAction = fileMenu->addAction("New Scene");
    newAction->setShortcut(QKeySequence::New);
    connect(newAction, &QAction::triggered, this, &MainWindow::OnNewScene);

    QAction* openAction = fileMenu->addAction("Open Scene...");
    openAction->setShortcut(QKeySequence::Open);
    connect(openAction, &QAction::triggered, this, &MainWindow::OnOpenScene);

    QAction* saveAction = fileMenu->addAction("Save Scene");
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, &MainWindow::OnSaveScene);

    QAction* saveAsAction = fileMenu->addAction("Save Scene As...");
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    connect(saveAsAction, &QAction::triggered, this, &MainWindow::OnSaveSceneAs);

    QMenu* autoSaveMenu = fileMenu->addMenu("Auto-Save");
    auto* autoSaveGroup = new QActionGroup(this);
    autoSaveGroup->setExclusive(true);
    const std::pair<const char*, int> autoSaveOpts[5]{
        {"Off", 0}, {"Every 1 min", 60}, {"Every 2 min", 120}, {"Every 5 min", 300}, {"Every 10 min", 600}
    };
    const int savedInterval = QSettings("PiEngine", "Editor").value("autosave/intervalSec", 120).toInt();
    for (int i = 0; i < 5; ++i) {
        QAction* act = autoSaveMenu->addAction(autoSaveOpts[i].first);
        act->setCheckable(true);
        act->setChecked(savedInterval == autoSaveOpts[i].second);
        autoSaveGroup->addAction(act);
        autoSaveActions_[i] = act;
        const int sec = autoSaveOpts[i].second;
        connect(act, &QAction::triggered, this, [this, sec]() {
            autoSaveIntervalSec_ = sec;
            QSettings("PiEngine", "Editor").setValue("autosave/intervalSec", sec);
            if (sec > 0) {
                autoSaveTimer_.start(sec * 1000);
                Logger::Instance().Info("[AutoSave] Enabled (every " + std::to_string(sec / 60) + " min).");
            } else {
                autoSaveTimer_.stop();
                Logger::Instance().Info("[AutoSave] Disabled.");
            }
        });
    }
    autoSaveMenu->addSeparator();
    connect(autoSaveMenu->addAction("Restore Last Auto-Save..."), &QAction::triggered, this, &MainWindow::OnRestoreAutoSave);

    fileMenu->addSeparator();

    QAction* exportGameAction = fileMenu->addAction("Export Game (Standalone)...");
    exportGameAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    connect(exportGameAction, &QAction::triggered, this, &MainWindow::OnExportStandaloneGame);

    QAction* mrqAction = fileMenu->addAction(MaterialIcons::Get("movie", QColor("#dce0e8"), 16), "Film / Camera Rail (MP4)...");
    connect(mrqAction, &QAction::triggered, this, &MainWindow::OnOpenMovieRenderQueue);

    QAction* exportPakAction = fileMenu->addAction("Export Package (.pipak)...");
    exportPakAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    connect(exportPakAction, &QAction::triggered, this, &MainWindow::OnExportPackage);

    screenshotAction_ = fileMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#dce0e8"), 16), "Save Screenshot (PNG)...");
    screenshotAction_->setShortcut(QKeySequence(Qt::Key_F12));
    connect(screenshotAction_, &QAction::triggered, this, &MainWindow::OnSaveScreenshot);

    fileMenu->addSeparator();

    QAction* launcherAction = fileMenu->addAction("Project Launcher...");
    connect(launcherAction, &QAction::triggered, this, [this]() {
        if (!ConfirmDiscardChanges()) return;
        returnToLauncher_ = true;
        close();
    });

    QAction* projectSettingsAction = fileMenu->addAction(MaterialIcons::Get("settings", QColor("#dce0e8"), 16), "Project Settings...");
    connect(projectSettingsAction, &QAction::triggered, this, &MainWindow::OnProjectSettings);

    QAction* selfTestAction = fileMenu->addAction(MaterialIcons::Get("bug_report", QColor("#dce0e8"), 16), "Run Engine Self-Test");
    connect(selfTestAction, &QAction::triggered, this, &MainWindow::OnRunSelfTest);

    fileMenu->addSeparator();
    connect(fileMenu->addAction("Import OpenUSD Stage (.usd/.usda/.usdc)..."), &QAction::triggered, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, "Import OpenUSD Stage", QString(),
            "OpenUSD Stages (*.usd *.usda *.usdc *.usdz);;All Files (*.*)");
        if (path.isEmpty()) return;
        const QString expDir = !currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/USD")
            : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets/USD") : QDir::tempPath());
        uint32_t created = 0;
        std::string err;
        PushUndoSnapshot("Import OpenUSD Stage");
        if (!UsdLoader::ImportStageIntoScene(path.toStdString(), scene_, expDir.toStdString(), created, err)) {
            QMessageBox::warning(this, "OpenUSD Import Failed", QString::fromStdString(err));
            return;
        }
        MarkDirty(true);
        RebuildHierarchy();
        Logger::Instance().Info("Imported OpenUSD stage '" + path.toStdString() + "' (" + std::to_string(created) + " entities).");
    });
    connect(fileMenu->addAction("Export Scene to OpenUSD (.usda/.usdc)..."), &QAction::triggered, this, [this]() {
        const QString path = QFileDialog::getSaveFileName(
            this, "Export Scene to OpenUSD", "scene.usda",
            "OpenUSD ASCII (*.usda);;OpenUSD Crate (*.usdc);;USD (*.usd)");
        if (path.isEmpty()) return;
        std::string err;
        if (!UsdLoader::ExportSceneToUsd(scene_, path.toStdString(), err)) {
            QMessageBox::warning(this, "OpenUSD Export Failed", QString::fromStdString(err));
            return;
        }
        Logger::Instance().Info("Exported OpenUSD stage: " + path.toStdString());
    });

    QAction* exitAction = fileMenu->addAction("Exit");
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QWidget::close);

    // Edit Menu (Undo / Redo)
    QMenu* editMenu = mb->addMenu("Edit");

    undoAction_ = editMenu->addAction(MaterialIcons::Get("undo", QColor("#dce0e8"), 16), "Undo");
    undoAction_->setShortcut(QKeySequence::Undo);
    undoAction_->setEnabled(false);
    connect(undoAction_, &QAction::triggered, this, &MainWindow::OnUndo);

    redoAction_ = editMenu->addAction(MaterialIcons::Get("redo", QColor("#dce0e8"), 16), "Redo");
    redoAction_->setShortcut(QKeySequence::Redo);
    redoAction_->setEnabled(false);
    connect(redoAction_, &QAction::triggered, this, &MainWindow::OnRedo);

    editMenu->addSeparator();
    QAction* copyEntAct = editMenu->addAction("Copy Entity");
    copyEntAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_C));
    copyEntAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(copyEntAct, &QAction::triggered, this, &MainWindow::OnCopySelected);
    QAction* groupEntAct = editMenu->addAction("Group Selected");
    groupEntAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    groupEntAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(groupEntAct, &QAction::triggered, this, &MainWindow::OnGroupSelected);
    QAction* pasteEntAct = editMenu->addAction("Paste Entity");
    pasteEntAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_V));
    pasteEntAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(pasteEntAct, &QAction::triggered, this, &MainWindow::OnPasteEntity);

    editMenu->addSeparator();
    QAction* paletteAct = editMenu->addAction(MaterialIcons::Get("search", QColor("#dce0e8"), 16), "Command Palette...");
    paletteAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    connect(paletteAct, &QAction::triggered, this, &MainWindow::OpenCommandPalette);

    // Simulation Menu
    QMenu* simMenu = mb->addMenu("Simulation");

    playAction_ = simMenu->addAction(MakeMaterialPlayIcon(QColor(0x22, 0xc5, 0x5e)), "Play");
    playAction_->setToolTip("Play / Stop Simulation (F5)");
    playAction_->setShortcut(QKeySequence(Qt::Key_F5));
    connect(playAction_, &QAction::triggered, this, &MainWindow::OnPlayToggle);

    pauseAction_ = simMenu->addAction(MakeMaterialPauseIcon(QColor(0xdc, 0xe0, 0xe8)), "Pause");
    pauseAction_->setCheckable(true);
    pauseAction_->setToolTip("Pause / Resume Simulation (F6)");
    pauseAction_->setShortcut(QKeySequence(Qt::Key_F6));
    connect(pauseAction_, &QAction::triggered, this, &MainWindow::OnPauseToggle);

    stopAction_ = simMenu->addAction(MakeMaterialStopIcon(QColor(0xef, 0x44, 0x44)), "Stop");
    stopAction_->setToolTip("Stop Simulation (Shift+F5)");
    stopAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    connect(stopAction_, &QAction::triggered, this, &MainWindow::OnStopSimulation);

    // Entity Menu
    QMenu* entityMenu = mb->addMenu("Entity");

    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Cube"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cube); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Sphere"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Sphere); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Capsule"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Capsule); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Cylinder"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cylinder); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Pyramid"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Pyramid); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Plane"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Plane); });
    entityMenu->addSeparator();
    connect(entityMenu->addAction(MaterialIcons::Get("wb_sunny", QColor("#facc15"), 16), "Add Directional Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Directional); });
    connect(entityMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Add Point Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Point); });
    connect(entityMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Add Spot Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Spot); });
    entityMenu->addSeparator();
    connect(entityMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), 16), "Add Camera"), &QAction::triggered, this, &MainWindow::OnAddCameraEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("folder", QColor("#9ca3af"), 16), "Add Empty"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Empty); });
    connect(entityMenu->addAction(MaterialIcons::Get("check_box_outline_blank", QColor("#fde047"), 16), "Add Trigger Zone"), &QAction::triggered, this, &MainWindow::OnAddTriggerEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("volume_up", QColor("#c084fc"), 16), "Add Audio Source"), &QAction::triggered, this, &MainWindow::OnAddAudioSourceEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("auto_awesome", QColor("#fb923c"), 16), "Add Parci Particle Emitter"), &QAction::triggered, this, &MainWindow::OnAddParciEmitterEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("timeline", QColor("#f472b6"), 16), "Add Spline Path"), &QAction::triggered, this, &MainWindow::OnAddSplineEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("layers", QColor("#38bdf8"), 16), "Add Water Plane"), &QAction::triggered, this, &MainWindow::OnAddWaterEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("insert_photo", QColor("#4ade80"), 16), "Add Sprite 3D"), &QAction::triggered, this, &MainWindow::OnAddSpriteEntity);
    QMenu* uiSubMenu = entityMenu->addMenu("UI Canvas");
    connect(uiSubMenu->addAction("Add UI Panel"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::Panel); });
    connect(uiSubMenu->addAction("Add UI Label"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::Label); });
    connect(uiSubMenu->addAction("Add UI Progress Bar"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::ProgressBar); });
    connect(uiSubMenu->addAction("Add UI Crosshair"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::Crosshair); });
    connect(entityMenu->addAction("Bake Navigation Grid"), &QAction::triggered, this, &MainWindow::OnBakeNavGrid);

    entityMenu->addSeparator();

    connect(entityMenu->addAction("Import Model..."), &QAction::triggered, this, &MainWindow::OnImportModel);
    connect(entityMenu->addAction("Import Fab / Unreal Asset (.uasset / .zip)..."), &QAction::triggered, this, &MainWindow::OnImportModel);
    connect(entityMenu->addAction("Generate Procedural Terrain..."), &QAction::triggered, this, &MainWindow::OnGenerateProceduralTerrain);
    connect(entityMenu->addAction("Terrain Sculpt Brush..."), &QAction::triggered, this, &MainWindow::OnOpenTerrainSculptDialog);
    connect(entityMenu->addAction("Asset Placement Brush..."), &QAction::triggered, this, &MainWindow::OnOpenAssetPlacementDialog);
    connect(entityMenu->addAction("Generate Spline Mesh..."), &QAction::triggered, this, &MainWindow::OnGenerateSplineMeshDialog);
    connect(entityMenu->addAction("Generate Procedural Building..."), &QAction::triggered, this, &MainWindow::OnGenerateBuildingDialog);
    connect(entityMenu->addAction("Generate Procedural PBR Textures..."), &QAction::triggered, this, &MainWindow::OnGeneratePbrTextures);
    connect(entityMenu->addAction("Scatter Props on Terrain..."), &QAction::triggered, this, &MainWindow::OnScatterProps);
    QAction* snapGroundAct = entityMenu->addAction("Snap to Ground");
    snapGroundAct->setShortcut(QKeySequence(Qt::Key_End));
    connect(snapGroundAct, &QAction::triggered, this, &MainWindow::OnSnapSelectedToGround);
    compressMeshAction_ = entityMenu->addAction("Compress Mesh (.drc)...");
    connect(compressMeshAction_, &QAction::triggered, this, &MainWindow::OnCompressSelectedMeshDraco);

    entityMenu->addSeparator();

    duplicateAction_ = entityMenu->addAction(MaterialIcons::Get("content_copy", QColor("#dce0e8"), 16), "Duplicate Selected");
    duplicateAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    connect(duplicateAction_, &QAction::triggered, this, &MainWindow::OnDuplicateSelected);

    deleteAction_ = entityMenu->addAction(MaterialIcons::Get("delete", QColor("#dce0e8"), 16), "Delete Selected");
    connect(deleteAction_, &QAction::triggered, this, &MainWindow::OnDeleteSelected);

    // View Menu
    QMenu* viewMenu = mb->addMenu("View");

    focusAction_ = viewMenu->addAction(MaterialIcons::Get("center_focus_strong", QColor("#dce0e8"), 16), "Focus");
    connect(focusAction_, &QAction::triggered, this, &MainWindow::OnFocusSelected);

    QAction* resetCamAction = viewMenu->addAction("Reset Camera");
    connect(resetCamAction, &QAction::triggered, this, &MainWindow::OnResetCamera);

    viewMenu->addSeparator();

    toggleGridAction_ = viewMenu->addAction(MaterialIcons::Get("grid_on", QColor("#dce0e8"), 16), "Grid");
    toggleGridAction_->setCheckable(true);
    toggleGridAction_->setChecked(true);
    connect(toggleGridAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowGrid(checked);
    });

    toggleBoundsAction_ = viewMenu->addAction(MaterialIcons::Get("check_box_outline_blank", QColor("#dce0e8"), 16), "Bounds");
    toggleBoundsAction_->setCheckable(true);
    toggleBoundsAction_->setChecked(true);
    connect(toggleBoundsAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowSelectionBounds(checked);
    });

    toggleCollidersAction_ = viewMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#dce0e8"), 16), "Colliders");
    toggleCollidersAction_->setCheckable(true);
    toggleCollidersAction_->setChecked(false);
    connect(toggleCollidersAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowPhysicsColliders(checked);
    });

    toggleAiDebugAction_ = viewMenu->addAction("AI Debug (')");
    toggleAiDebugAction_->setCheckable(true);
    toggleAiDebugAction_->setChecked(false);
    connect(toggleAiDebugAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowAiDebug(checked);
        aiSystem_.Step(scene_, navGrid_.IsBaked() ? &navGrid_ : nullptr, 0.0f);
        PushAiDebugToViewport();
    });

    toggleHudAction_ = viewMenu->addAction(MaterialIcons::Get("subtitles", QColor("#dce0e8"), 16), "HUD");
    toggleHudAction_->setCheckable(true);
    toggleHudAction_->setChecked(false);
    connect(toggleHudAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowHud(checked);
    });

    lockCamAction_ = viewMenu->addAction(MaterialIcons::Get("lock", QColor("#dce0e8"), 16), "Lock Camera to Selected");
    lockCamAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
    lockCamAction_->setCheckable(true);
    lockCamAction_->setChecked(false);
    connect(lockCamAction_, &QAction::triggered, this, &MainWindow::OnToggleLockViewportCamera);

    QMenu* backendMenu = viewMenu->addMenu("Graphics Backend");
    auto* backendGroup = new QActionGroup(this);
    backendGroup->setExclusive(true);
    const std::pair<const char*, GraphicsBackend> backendOptions[4]{
        {"DirectX 12 (Primary — Full PBR/DXR/Shadows/Clouds)", GraphicsBackend::DX12},
        {"DirectX 11 (PBR/2048 Shadows/IBL/Mipmaps)", GraphicsBackend::DX11},
        {"Vulkan (PBR/2048 Shadows/Sky/IBL/Mipmaps)", GraphicsBackend::Vulkan},
        {"OpenGL (PBR/2048 Shadows/Sky/IBL/Mipmaps)", GraphicsBackend::OpenGL}
    };
    for (int i = 0; i < 5; ++i) backendActions_[i] = nullptr;
    for (int idx = 0; idx < 4; ++idx) {
        const auto& [label, bk] = backendOptions[idx];
        QAction* act = backendMenu->addAction(label);
        act->setCheckable(true);
        const bool avail = IsGraphicsBackendAvailableOnHost(bk);
        act->setEnabled(avail);
        if (!avail) {
            act->setToolTip(QString("%1 is not available on this OS/build.").arg(GraphicsBackendName(bk)));
        }
        backendGroup->addAction(act);
        backendActions_[idx] = act;
        connect(act, &QAction::triggered, this, [this, bk]() {
            std::string err;
            if (!SwitchGraphicsBackend(bk, err)) {
                QMessageBox::warning(this, "Graphics Backend Switch Failed", QString::fromStdString(err));
            }
        });
    }
    UpdateBackendMenuChecks();

    QAction* rayTracingAct = viewMenu->addAction("Ray Tracing (DXR 1.1)");
    rayTracingAct->setCheckable(true);
    rayTracingAct->setChecked(ConsoleVars::Instance().GetBool("r.raytracing", true));
    rayTracingAct->setToolTip("Hardware DXR 1.1 Inline Ray Tracing (RayQuery shadows & hemisphere AO). Requires DX12 + 1x MSAA / DLSS.");
    connect(rayTracingAct, &QAction::toggled, this, [this](bool on) {
        ConsoleVars::Instance().SetFloat("r.raytracing", on ? 1.0f : 0.0f);
        const uint32_t msaa = viewportWindow_ ? viewportWindow_->GetMsaaSamples() : 4u;
        if (on && msaa > 1u) {
            statusBar()->showMessage("DXR 1.1 enabled — switch Anti-Aliasing to Off (1x) or enable DLSS to trace rays.", 6000);
        } else {
            statusBar()->showMessage(on ? "DXR 1.1 Hardware Ray Tracing ON" : "DXR 1.1 Hardware Ray Tracing OFF", 4000);
        }
        Logger::Instance().Info(on
            ? "[DXR] Hardware Ray Tracing enabled (r.raytracing 1; active in 1x MSAA / DLSS mode on DXR 1.1 GPUs)."
            : "[DXR] Hardware Ray Tracing disabled (r.raytracing 0).");
    });

    QAction* rtReflAct = viewMenu->addAction("RT Reflections (DXR 1.1)");
    rtReflAct->setCheckable(true);
    rtReflAct->setChecked(ConsoleVars::Instance().GetBool("r.rt.reflections", true));
    rtReflAct->setToolTip("Hardware DXR 1.1 hit-colored reflection rays (r.rt.reflections).");
    connect(rtReflAct, &QAction::toggled, this, [](bool on) {
        ConsoleVars::Instance().SetFloat("r.rt.reflections", on ? 1.0f : 0.0f);
        Logger::Instance().Info(on
            ? "[DXR] Ray-Traced Reflections enabled (r.rt.reflections 1)."
            : "[DXR] Ray-Traced Reflections disabled (r.rt.reflections 0).");
    });

    QMenu* aaMenu = viewMenu->addMenu("Anti-Aliasing");
    auto* aaGroup = new QActionGroup(this);
    aaGroup->setExclusive(true);
    const std::pair<const char*, uint32_t> aaOptions[5]{
        {"Off (1x)", 1u},
        {"2x MSAA",  2u},
        {"4x MSAA",  4u},
        {"8x MSAA",  8u},
        {"16x MSAA", 16u}
    };
    for (int idx = 0; idx < 5; ++idx) {
        const auto& [label, samples] = aaOptions[idx];
        QAction* act = aaMenu->addAction(label);
        act->setCheckable(true);
        if (samples == 4u) act->setChecked(true);
        aaGroup->addAction(act);
        msaaActions_[idx] = act;
        connect(act, &QAction::triggered, this, [this, samples]() {
            if (!viewportWindow_) return;
            viewportWindow_->SetMsaaSamples(samples);
            const uint32_t active = viewportWindow_->GetMsaaSamples();
            static constexpr uint32_t kVals[5]{1u, 2u, 4u, 8u, 16u};
            for (int k = 0; k < 5; ++k) {
                if (msaaActions_[k]) {
                    const bool blk = msaaActions_[k]->blockSignals(true);
                    msaaActions_[k]->setChecked(kVals[k] == active);
                    msaaActions_[k]->blockSignals(blk);
                }
            }
            UpdateHudOverlayText();
        });
    }

    QMenu* dlssMenu = viewMenu->addMenu("NVIDIA DLSS");
    auto* dlssGroup = new QActionGroup(this);
    dlssGroup->setExclusive(true);
    const std::pair<const char*, DlssMode> dlssOptions[6]{
        {"Off",               DlssMode::Off},
        {"DLAA",              DlssMode::DLAA},
        {"Quality",           DlssMode::Quality},
        {"Balanced",          DlssMode::Balanced},
        {"Performance",       DlssMode::Performance},
        {"Ultra Performance", DlssMode::UltraPerformance}
    };
    QAction* dlssOffAct = nullptr;
    for (const auto& [label, mode] : dlssOptions) {
        QAction* act = dlssMenu->addAction(label);
        act->setCheckable(true);
        if (mode == DlssMode::Off) {
            act->setChecked(true);
            dlssOffAct = act;
        }
        dlssGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, mode, act, dlssOffAct]() {
            if (viewportWindow_) {
                if (!viewportWindow_->SetDlssMode(mode) && mode != DlssMode::Off) {
                    act->setChecked(false);
                    if (dlssOffAct) dlssOffAct->setChecked(true);
                    std::string reason = viewportWindow_->GetDlssStatus();
                    if (reason.empty()) {
                        reason = "nvngx_dlss.dll not found next to the executable. Place nvngx_dlss.dll beside PiEngine.exe to enable NVIDIA DLSS.";
                    }
                    const QString qReason = QString::fromStdString(reason);
                    statusBar()->showMessage("NVIDIA DLSS unavailable: " + qReason, 8000);
                    QMessageBox::warning(this, "NVIDIA DLSS Unavailable", qReason);
                }
                UpdateHudOverlayText();
            }
        });
    }

    viewMenu->addSeparator();
    QMenu* scalMenu = viewMenu->addMenu("Scalability");
    auto* scalGroup = new QActionGroup(this);
    scalGroup->setExclusive(true);
    for (int i = 0; i < 5; ++i) {
        QAction* act = scalMenu->addAction(ConsoleVars::ScalabilityPresetName(i));
        act->setCheckable(true);
        if (i == ConsoleVars::Instance().GetInt("r.scalability", 2)) act->setChecked(true);
        scalGroup->addAction(act);
        scalabilityActions_[i] = act;
        connect(act, &QAction::triggered, this, [this, i]() {
            std::string msg;
            ConsoleVars::Instance().ApplyScalabilityPreset(i, &msg);
            Logger::Instance().Info(msg);
            UpdateScalabilityChecks();
            if (viewportWindow_) viewportWindow_->RequestRender();
        });
    }

    viewMenu->addSeparator();
    QAction* cullingAct = viewMenu->addAction("Frustum Culling");
    cullingAct->setCheckable(true);
    cullingAct->setChecked(true);
    connect(cullingAct, &QAction::toggled, this, [this](bool checked) {
        if (viewportWindow_) viewportWindow_->SetFrustumCulling(checked);
    });
    auto* gizmoGroup = new QActionGroup(this);
    gizmoGroup->setExclusive(true);

    gizmoMoveAction_ = viewMenu->addAction("Move");
    gizmoMoveAction_->setCheckable(true);
    gizmoMoveAction_->setChecked(true);
    gizmoMoveAction_->setToolTip("Move Gizmo (1)");
    gizmoGroup->addAction(gizmoMoveAction_);
    connect(gizmoMoveAction_, &QAction::triggered, this, [this]() {
        viewportWindow_->SetGizmoMode(GizmoMode::Translate);
    });

    gizmoRotateAction_ = viewMenu->addAction("Rotate");
    gizmoRotateAction_->setCheckable(true);
    gizmoRotateAction_->setToolTip("Rotate Gizmo (2)");
    gizmoGroup->addAction(gizmoRotateAction_);
    connect(gizmoRotateAction_, &QAction::triggered, this, [this]() {
        viewportWindow_->SetGizmoMode(GizmoMode::Rotate);
    });

    gizmoScaleAction_ = viewMenu->addAction("Scale");
    gizmoScaleAction_->setCheckable(true);
    gizmoScaleAction_->setToolTip("Scale Gizmo (3)");
    gizmoGroup->addAction(gizmoScaleAction_);
    connect(gizmoScaleAction_, &QAction::triggered, this, [this]() {
        viewportWindow_->SetGizmoMode(GizmoMode::Scale);
    });

    viewMenu->addSeparator();
    viewMenu->addAction(hierarchyDock_->toggleViewAction());
    viewMenu->addAction(inspectorDock_->toggleViewAction());
    viewMenu->addAction(consoleDock_->toggleViewAction());
    if (fileDock_) viewMenu->addAction(fileDock_->toggleViewAction());
    if (timelineDock_) viewMenu->addAction(timelineDock_->toggleViewAction());
    if (profilerDock_) viewMenu->addAction(profilerDock_->toggleViewAction());
    if (historyDock_) viewMenu->addAction(historyDock_->toggleViewAction());
    if (audioMixerDock_) viewMenu->addAction(audioMixerDock_->toggleViewAction());
    if (sceneStatsDock_) viewMenu->addAction(sceneStatsDock_->toggleViewAction());
    if (filmRailDock_) viewMenu->addAction(filmRailDock_->toggleViewAction());

    viewMenu->addSeparator();
    auto addViewModeAction = [this, viewMenu](const char* label, ViewportViewMode mode, const char* shortcut) {
        QAction* act = viewMenu->addAction(label);
        act->setShortcut(QKeySequence(shortcut));
        connect(act, &QAction::triggered, this, [this, mode]() {
            if (viewportWindow_) viewportWindow_->SetViewMode(mode);
            if (vpViewModeCombo_) {
                const int idx = vpViewModeCombo_->findData(static_cast<int>(mode));
                if (idx >= 0) {
                    const bool blocked = vpViewModeCombo_->blockSignals(true);
                    vpViewModeCombo_->setCurrentIndex(idx);
                    vpViewModeCombo_->blockSignals(blocked);
                }
            }
        });
    };
    addViewModeAction("View Mode: Wireframe", ViewportViewMode::Wireframe, "Alt+2");
    addViewModeAction("View Mode: Unlit", ViewportViewMode::Unlit, "Alt+3");
    addViewModeAction("View Mode: Lit", ViewportViewMode::Lit, "Alt+4");
    addViewModeAction("View Mode: Normals", ViewportViewMode::Normals, "Alt+5");

    viewMenu->addSeparator();
    QAction* maxVpAct = viewMenu->addAction("Maximize Viewport");
    maxVpAct->setShortcut(QKeySequence("Ctrl+Shift+F"));
    connect(maxVpAct, &QAction::triggered, this, &MainWindow::ToggleMaximizeViewport);
    connect(viewMenu->addAction("Reset UE5 Layout"), &QAction::triggered, this, &MainWindow::ResetUe5Layout);

    viewMenu->addSeparator();
    QMenu* bmMenu = viewMenu->addMenu("Camera Bookmarks");
    for (int i = 0; i < 5; ++i) {
        connect(bmMenu->addAction(QString("Save Bookmark %1").arg(i + 1)), &QAction::triggered, this, [this, i]() { SaveCameraBookmark(i); });
    }
    bmMenu->addSeparator();
    for (int i = 0; i < 5; ++i) {
        connect(bmMenu->addAction(QString("Jump to Bookmark %1").arg(i + 1)), &QAction::triggered, this, [this, i]() { JumpCameraBookmark(i); });
    }

    BuildToolsMenu(mb);
}

void MainWindow::BuildToolBar() {
    QToolBar* tb = addToolBar("Main Toolbar");
    tb->setObjectName("MainToolBar");
    tb->setMovable(false);
    tb->setIconSize(QSize(18, 18));
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    // Primary Play/Stop toggle button shows large green Material Play icon in Edit mode,
    // and switches to large red Material Stop square icon while playing/paused.
    tb->addAction(playAction_);
    if (QToolButton* playBtn = qobject_cast<QToolButton*>(tb->widgetForAction(playAction_))) {
        playBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        playBtn->setIconSize(QSize(26, 26));
        playBtn->setFixedSize(40, 34);
        playBtn->setStyleSheet("QToolButton { padding: 0px; margin: 0px; border: none; border-radius: 6px; }");
    }
    tb->addAction(pauseAction_);
    if (QToolButton* pauseBtn = qobject_cast<QToolButton*>(tb->widgetForAction(pauseAction_))) {
        pauseBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        pauseBtn->setIconSize(QSize(24, 24));
        pauseBtn->setFixedSize(36, 34);
        pauseBtn->setStyleSheet("QToolButton { padding: 0px; margin: 0px; border: none; border-radius: 6px; }");
    }
    tb->addSeparator();

    gizmoMoveAction_->setIcon(MaterialIcons::Get("open_with", QColor("#dce0e8"), 18));
    gizmoRotateAction_->setIcon(MaterialIcons::Get("rotate_right", QColor("#dce0e8"), 18));
    gizmoScaleAction_->setIcon(MaterialIcons::Get("aspect_ratio", QColor("#dce0e8"), 18));
    tb->addAction(gizmoMoveAction_);
    tb->addAction(gizmoRotateAction_);
    tb->addAction(gizmoScaleAction_);
    for (QAction* a : {gizmoMoveAction_, gizmoRotateAction_, gizmoScaleAction_}) {
        if (QToolButton* btn = qobject_cast<QToolButton*>(tb->widgetForAction(a))) {
            btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
            btn->setFixedSize(32, 30);
        }
    }
    tb->addSeparator();

    toggleSnapAction_ = new QAction(MaterialIcons::Get("straighten", QColor("#dce0e8"), 18), "Snap", this);
    toggleSnapAction_->setCheckable(true);
    toggleSnapAction_->setChecked(false);
    toggleSnapAction_->setToolTip("Toggle Gizmo Snapping (or hold Ctrl while dragging)");
    tb->addAction(toggleSnapAction_);
    if (QToolButton* snapBtn = qobject_cast<QToolButton*>(tb->widgetForAction(toggleSnapAction_))) {
        snapBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        snapBtn->setFixedSize(32, 30);
    }
    snapStepCombo_ = new QComboBox();
    snapStepCombo_->addItem("0.25m", 0.25);
    snapStepCombo_->addItem("0.5m", 0.50);
    snapStepCombo_->addItem("1.0m", 1.00);
    snapStepCombo_->addItem("2.0m", 2.00);
    snapStepCombo_->setCurrentIndex(1);
    snapStepCombo_->setFixedWidth(64);
    tb->addWidget(snapStepCombo_);
    auto applySnap = [this]() {
        if (!viewportWindow_) return;
        GizmoSnapSettings s = viewportWindow_->GetGizmoSnap();
        s.enabled = toggleSnapAction_ && toggleSnapAction_->isChecked();
        s.moveStep = snapStepCombo_ ? static_cast<float>(snapStepCombo_->currentData().toDouble()) : 0.5f;
        viewportWindow_->SetGizmoSnap(s);
    };
    connect(toggleSnapAction_, &QAction::toggled, this, applySnap);
    connect(snapStepCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, applySnap);
    tb->addSeparator();

    camSpeedSpin_ = new QDoubleSpinBox();
    camSpeedSpin_->setRange(0.5, 250.0);
    camSpeedSpin_->setSingleStep(1.0);
    camSpeedSpin_->setDecimals(1);
    camSpeedSpin_->setSuffix(" m/s");
    camSpeedSpin_->setValue(viewportWindow_ ? viewportWindow_->MoveSpeed() : 12.0);
    camSpeedSpin_->setFixedWidth(82);
    camSpeedSpin_->setToolTip("Camera Move Speed (WASD / Arrows / Q-E-Space-C · Shift 3x · RMB Fly-Look · Alt+LMB Orbit · MMB Pan · RMB+Wheel Speed)");
    tb->addWidget(camSpeedSpin_);
    connect(camSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (viewportWindow_) viewportWindow_->SetMoveSpeed(static_cast<float>(v));
    });
    if (viewportWindow_) {
        connect(viewportWindow_, &DX12ViewportWindow::moveSpeedChanged, this, [this](float spd) {
            if (camSpeedSpin_) {
                camSpeedSpin_->blockSignals(true);
                camSpeedSpin_->setValue(spd);
                camSpeedSpin_->blockSignals(false);
            }
        });
    }

    auto* spacer = new QWidget();
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);

    QAction* bpAction = tb->addAction(MaterialIcons::Get("account_tree", QColor("#dce0e8"), 18), "Blueprint");
    bpAction->setToolTip("Open Blueprint Editor");
    connect(bpAction, &QAction::triggered, this, [this]() {
        if (const Entity* sel = scene_.FindEntity(selectedEntityId_); sel &&
            QString::fromStdString(sel->script.scriptPath).endsWith(".piblueprint", Qt::CaseInsensitive)) {
            OpenBlueprintEditor(sel->script.scriptPath);
        } else {
            OpenBlueprintEditor({});
        }
    });
}


} // namespace Pi
