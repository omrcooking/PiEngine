#include "Editor/AudioMixerWidget.hpp"
#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/HistoryWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/MaterialPreviewWidget.hpp"
#include "Editor/MovieMakerDialog.hpp"
#include "Editor/ProfilerWidget.hpp"
#include "Editor/ProjectManager.hpp"
#include "Editor/SceneStatsWidget.hpp"
#include "Editor/ScriptEditorDialog.hpp"
#include "Editor/TimelineWidget.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/MovieRenderQueue.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <filesystem>
#include <string>

namespace Pi {

void MainWindow::BuildConsoleDock() {
    consoleDock_ = new QDockWidget("Console", this);
    consoleDock_->setObjectName("ConsoleDock");
    consoleDock_->setMinimumHeight(130);

    auto* container = new QWidget();
    auto* layout = new QVBoxLayout(container);
    layout->setContentsMargins(6, 4, 6, 6);
    layout->setSpacing(4);

    auto* bar = new QHBoxLayout();
    filterInfo_ = new QCheckBox("Info");
    filterWarn_ = new QCheckBox("Warn");
    filterError_ = new QCheckBox("Error");
    filterInfo_->setChecked(true);
    filterWarn_->setChecked(true);
    filterError_->setChecked(true);

    auto* clearBtn = new QPushButton("Clear");
    connect(filterInfo_, &QCheckBox::toggled, this, &MainWindow::OnRebuildConsoleView);
    connect(filterWarn_, &QCheckBox::toggled, this, &MainWindow::OnRebuildConsoleView);
    connect(filterError_, &QCheckBox::toggled, this, &MainWindow::OnRebuildConsoleView);
    connect(clearBtn, &QPushButton::clicked, this, &MainWindow::OnClearConsole);

    bar->addWidget(filterInfo_);
    bar->addWidget(filterWarn_);
    bar->addWidget(filterError_);
    bar->addStretch(1);
    bar->addWidget(clearBtn);
    layout->addLayout(bar);

    consoleOutput_ = new QPlainTextEdit();
    consoleOutput_->setReadOnly(true);
    consoleOutput_->setMaximumBlockCount(1000);
    QFont mono("Consolas");
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    consoleOutput_->setFont(mono);
    layout->addWidget(consoleOutput_, 1);

    auto* replBar = new QHBoxLayout();
    replBar->setSpacing(6);
    auto* replPrompt = new QLabel("Lua >");
    replPrompt->setFont(mono);
    replPrompt->setStyleSheet("QLabel { color: #3975d6; font-weight: 700; }");
    luaReplInput_ = new QLineEdit();
    luaReplInput_->setFont(mono);
    luaReplInput_->setPlaceholderText("Run Lua command (e.g. log(\"hello\"), world_set_time_of_day(23), =1+2)...");
    luaReplInput_->installEventFilter(this);
    auto* replRunBtn = new QPushButton("Run");
    connect(luaReplInput_, &QLineEdit::returnPressed, this, &MainWindow::OnRunLuaReplCommand);
    connect(replRunBtn, &QPushButton::clicked, this, &MainWindow::OnRunLuaReplCommand);
    replBar->addWidget(replPrompt);
    replBar->addWidget(luaReplInput_, 1);
    replBar->addWidget(replRunBtn);
    layout->addLayout(replBar);

    scriptWatcher_ = new QFileSystemWatcher(this);
    connect(scriptWatcher_, &QFileSystemWatcher::fileChanged, this, &MainWindow::OnWatchedScriptChanged);

    consoleDock_->setWidget(container);
    addDockWidget(Qt::BottomDockWidgetArea, consoleDock_);
}

void MainWindow::BuildFilePanelDock() {
    fileDock_ = new QDockWidget("Files", this);
    fileDock_->setObjectName("FilesDock");
    fileDock_->setMinimumHeight(180);

    filePanel_ = new FilePanelWidget(this);
    const QString initialRoot = !currentProjectDir_.empty()
        ? QString::fromStdString(currentProjectDir_)
        : ProjectManager::DefaultProjectsRoot();
    filePanel_->SetRootDirectory(initialRoot);

    connect(filePanel_, &FilePanelWidget::openSceneRequested, this, [this](const QString& path) {
        if (ConfirmDiscardChanges()) OpenScenePath(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::openBlueprintRequested, this, [this](const QString& path) {
        OpenBlueprintEditor(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::openPrefabRequested, this, [this](const QString& path) {
        SpawnPrefabFromPath(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::openAnimationRequested, this, [this](const QString& path) {
        if (timelineDock_) { timelineDock_->show(); timelineDock_->raise(); }
        if (timelineWidget_) {
            timelineWidget_->SetSceneContext(&scene_, selectedEntityId_);
            timelineWidget_->LoadClipFile(path.toStdString());
        }
    });
    connect(filePanel_, &FilePanelWidget::applyMaterialRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            std::string err;
            if (!MaterialAsset::ApplyToEntity(*sel, path.toStdString(), err)) {
                QMessageBox::warning(this, "Apply Material", QString::fromStdString(err));
                return;
            }
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
            Logger::Instance().Info("Applied material '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });
    connect(filePanel_, &FilePanelWidget::previewMaterialRequested, this, [this](const QString& path) {
        MaterialComponent mat;
        std::string err;
        if (!MaterialAsset::LoadFromFileOrPak(mat, path.toStdString(), err)) {
            QMessageBox::warning(this, "Material Viewer", QString::fromStdString(err));
            return;
        }
        MaterialViewerDialog dlg(mat, QString::fromStdString(currentProjectDir_), path, this);
        if (dlg.exec() == QDialog::Accepted && dlg.ApplyRequested()) {
            if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
                PushUndoSnapshot();
                sel->material = dlg.ResultMaterial();
                sel->material.materialAssetPath = QDir::cleanPath(path).toStdString();
                if (simState_ == SimulationState::Edit) MarkDirty(true);
                RefreshInspector();
            }
        }
    });
    connect(filePanel_, &FilePanelWidget::openScriptRequested, this, [this](const QString& path) {
        const std::string p = path.toStdString();
        if (auto it = openScriptEditors_.find(p); it != openScriptEditors_.end() && it->second) {
            if (it->second->isMinimized()) it->second->showNormal();
            it->second->raise();
            it->second->activateWindow();
            return;
        }
        const Entity* sel = scene_.FindEntity(selectedEntityId_);
        auto* editor = new ScriptEditorDialog(&scriptEngine_, sel ? sel->id : 0u, sel ? sel->name : "Entity", p, nullptr);
        openScriptEditors_[p] = editor;
        editor->showMaximized();
    });
    connect(filePanel_, &FilePanelWidget::spawnModelRequested, this, [this](const QString& path) {
        SpawnModelFromPath(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::applyTextureRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            sel->material.texturePath = path.toStdString();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
            Logger::Instance().Info("Applied texture '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });
    connect(filePanel_, &FilePanelWidget::attachAudioRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            sel->audio.enabled = true;
            sel->audio.clipPath = path.toStdString();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
            Logger::Instance().Info("Attached audio '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });
    connect(filePanel_, &FilePanelWidget::attachScriptOrBlueprintRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            sel->script.enabled = true;
            sel->script.runOnStart = true;
            sel->script.scriptPath = path.toStdString();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RebuildHierarchy();
            RefreshInspector();
            Logger::Instance().Info("Attached '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });

    fileDock_->setWidget(filePanel_);
    addDockWidget(Qt::BottomDockWidgetArea, fileDock_);
    if (consoleDock_) {
        tabifyDockWidget(consoleDock_, fileDock_);
        fileDock_->raise();
    }
}

void MainWindow::BuildTimelineDock() {
    timelineDock_ = new QDockWidget("Timeline", this);
    timelineDock_->setObjectName("TimelineDock");
    timelineDock_->setMinimumHeight(180);

    timelineWidget_ = new TimelineWidget(this);
    if (!currentProjectDir_.empty()) {
        timelineWidget_->SetProjectDirectory(currentProjectDir_);
    }
    timelineWidget_->SetSceneContext(&scene_, selectedEntityId_);

    connect(timelineWidget_, &TimelineWidget::sceneModified, this, [this]() {
        RefreshEntityTransformReadout();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(timelineWidget_, &TimelineWidget::clipAssignedToEntity, this, [this](uint32_t entityId, const QString&) {
        if (filePanel_) filePanel_->Refresh();
        if (entityId == selectedEntityId_) RefreshInspector();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });

    timelineDock_->setWidget(timelineWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, timelineDock_);
    if (fileDock_) {
        tabifyDockWidget(fileDock_, timelineDock_);
        fileDock_->raise();
    } else if (consoleDock_) {
        tabifyDockWidget(consoleDock_, timelineDock_);
    }
}

void MainWindow::BuildProfilerDock() {
    profilerDock_ = new QDockWidget("Profiler", this);
    profilerDock_->setObjectName("ProfilerDock");
    profilerDock_->setMinimumHeight(180);

    profilerWidget_ = new ProfilerWidget(this);
    profilerDock_->setWidget(profilerWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, profilerDock_);
    if (timelineDock_) {
        tabifyDockWidget(timelineDock_, profilerDock_);
    } else if (fileDock_) {
        tabifyDockWidget(fileDock_, profilerDock_);
    } else if (consoleDock_) {
        tabifyDockWidget(consoleDock_, profilerDock_);
    }
    if (fileDock_) fileDock_->raise();
}

void MainWindow::BuildHistoryDock() {
    historyDock_ = new QDockWidget("History", this);
    historyDock_->setObjectName("HistoryDock");
    historyDock_->setMinimumHeight(180);

    historyWidget_ = new HistoryWidget(this);
    connect(historyWidget_, &HistoryWidget::undoRequested, this, &MainWindow::OnUndo);
    connect(historyWidget_, &HistoryWidget::redoRequested, this, &MainWindow::OnRedo);
    connect(historyWidget_, &HistoryWidget::clearRequested, this, [this]() {
        undoStack_.clear();
        redoStack_.clear();
        UpdateUndoRedoActions();
        RefreshHistoryView();
    });
    connect(historyWidget_, &HistoryWidget::jumpToUndoIndex, this, [this](int idx) {
        if (simState_ != SimulationState::Edit || idx < 0 || idx >= static_cast<int>(undoStack_.size())) return;
        const int steps = static_cast<int>(undoStack_.size()) - idx;
        for (int i = 0; i < steps; ++i) OnUndo();
    });
    connect(historyWidget_, &HistoryWidget::jumpToRedoIndex, this, [this](int idx) {
        if (simState_ != SimulationState::Edit || idx < 0 || idx >= static_cast<int>(redoStack_.size())) return;
        const int steps = static_cast<int>(redoStack_.size()) - idx;
        for (int i = 0; i < steps; ++i) OnRedo();
    });

    historyDock_->setWidget(historyWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, historyDock_);
    if (profilerDock_) tabifyDockWidget(profilerDock_, historyDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, historyDock_);
    if (fileDock_) fileDock_->raise();
    RefreshHistoryView();
}

void MainWindow::BuildAudioMixerDock() {
    audioMixerDock_ = new QDockWidget("Audio Mixer", this);
    audioMixerDock_->setObjectName("AudioMixerDock");
    audioMixerDock_->setMinimumHeight(180);

    audioMixerWidget_ = new AudioMixerWidget(this);
    connect(audioMixerWidget_, &AudioMixerWidget::MasterVolumeChanged, this, [this](float vol) {
        audioEngine_.SetMasterVolume(vol);
        RefreshWorldControls();
    });
    connect(audioMixerWidget_, &AudioMixerWidget::BusVolumeChanged, this, [this](AudioBus bus, float vol) {
        audioEngine_.SetBusVolume(bus, vol);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::ReverbMixChanged, this, [this](float mix01) {
        audioEngine_.SetReverbMix(mix01);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::LowPassChanged, this, [this](float hz) {
        audioEngine_.SetLowPassHz(hz);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::TestToneRequested, this, &MainWindow::OnPlayTestTone);
    connect(audioMixerWidget_, &AudioMixerWidget::StopAllRequested, this, &MainWindow::OnStopAllAudio);
    connect(audioMixerWidget_, &AudioMixerWidget::PlayEntityRequested, this, [this](uint32_t eid) {
        if (const Entity* e = scene_.FindEntity(eid)) {
            std::string err;
            audioEngine_.PlayEntityClip(*e, err);
        }
    });
    connect(audioMixerWidget_, &AudioMixerWidget::StopEntityRequested, this, [this](uint32_t eid) {
        audioEngine_.StopEntityClip(eid);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::EntityAudioChanged, this, [this](uint32_t eid, float vol, bool loop, bool spatial) {
        if (Entity* e = scene_.FindEntity(eid)) {
            e->audio.volume = vol;
            e->audio.loop = loop;
            e->audio.spatial = spatial;
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            if (eid == selectedEntityId_) RefreshInspector();
        }
    });

    audioMixerDock_->setWidget(audioMixerWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, audioMixerDock_);
    if (historyDock_) tabifyDockWidget(historyDock_, audioMixerDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, audioMixerDock_);
    if (fileDock_) fileDock_->raise();
    RefreshAudioMixer();
}

void MainWindow::BuildSceneStatsDock() {
    sceneStatsDock_ = new QDockWidget("Scene Statistics", this);
    sceneStatsDock_->setObjectName("SceneStatsDock");
    sceneStatsDock_->setMinimumHeight(180);

    sceneStatsWidget_ = new SceneStatsWidget(this);
    connect(sceneStatsWidget_, &SceneStatsWidget::EntitySelected, this, [this](uint32_t eid) {
        SelectEntity(eid, true);
    });
    connect(sceneStatsWidget_, &SceneStatsWidget::RefreshRequested, this, [this]() {
        if (!sceneStatsWidget_) return;
        const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        sceneStatsWidget_->Refresh(scene_, s, physicsWorld_.BodyCount(), ProfilerWidget::QueryProcessRamMB(), true);
    });
    sceneStatsDock_->setWidget(sceneStatsWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, sceneStatsDock_);
    if (audioMixerDock_) tabifyDockWidget(audioMixerDock_, sceneStatsDock_);
    else if (profilerDock_) tabifyDockWidget(profilerDock_, sceneStatsDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, sceneStatsDock_);
    if (fileDock_) fileDock_->raise();
}

void MainWindow::RefreshSceneStats() {
    if (!sceneStatsWidget_) return;
    const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
    sceneStatsWidget_->Refresh(scene_, s, physicsWorld_.BodyCount(), ProfilerWidget::QueryProcessRamMB());
}

void MainWindow::UpdateScalabilityChecks() {
    const int lvl = std::clamp(ConsoleVars::Instance().GetInt("r.scalability", 2), 0, 4);
    for (int i = 0; i < 5; ++i) {
        if (scalabilityActions_[i]) {
            const bool blocked = scalabilityActions_[i]->blockSignals(true);
            scalabilityActions_[i]->setChecked(i == lvl);
            scalabilityActions_[i]->blockSignals(blocked);
        }
    }
    if (vpScalabilityCombo_) {
        const bool blocked = vpScalabilityCombo_->blockSignals(true);
        vpScalabilityCombo_->setCurrentIndex(lvl);
        vpScalabilityCombo_->blockSignals(blocked);
    }
}

void MainWindow::RefreshAudioMixer() {
    if (!audioMixerWidget_) return;
    audioMixerWidget_->RefreshFromScene(scene_, audioEngine_.DeviceInfo(), audioEngine_.MasterVolume(), simState_ == SimulationState::Playing);
}

void MainWindow::OnAddUiElement(UiElementType type) {
    PushUndoSnapshot("Add UI Element");
    std::string label = "UI_" + std::string(UiElementTypeName(type));
    std::replace(label.begin(), label.end(), ' ', '_');
    Entity& e = scene_.CreateEntity(label, PrimitiveType::Empty);
    e.ui.enabled = true;
    e.ui.type = type;
    e.ui.showInEdit = true;
    if (type == UiElementType::Panel) {
        e.ui.x = 0.72f; e.ui.y = 0.04f; e.ui.width = 0.24f; e.ui.height = 0.06f;
        e.ui.text = "HUD PANEL"; e.ui.fontScale = 1.0f;
    } else if (type == UiElementType::Label) {
        e.ui.x = 0.04f; e.ui.y = 0.08f; e.ui.width = 0.20f; e.ui.height = 0.04f;
        e.ui.text = "Score: 0"; e.ui.fontScale = 1.25f;
        e.ui.accentColor = {0.95f, 0.97f, 1.0f, 1.0f};
    } else if (type == UiElementType::ProgressBar) {
        e.ui.x = 0.04f; e.ui.y = 0.90f; e.ui.width = 0.24f; e.ui.height = 0.036f;
        e.ui.text = "HEALTH 100%"; e.ui.value = 0.85f; e.ui.fontScale = 0.85f;
        e.ui.accentColor = {0.16f, 0.72f, 0.45f, 0.95f};
    } else if (type == UiElementType::Crosshair) {
        e.ui.x = 0.50f; e.ui.y = 0.50f; e.ui.width = 0.018f; e.ui.height = 0.003f;
        e.ui.text = ""; e.ui.accentColor = {0.95f, 0.98f, 1.0f, 0.88f};
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnAddSpriteEntity() {
    PushUndoSnapshot("Add 2D Sprite");
    Entity& e = scene_.CreateEntity("Sprite2D", PrimitiveType::Empty);
    e.transform.position = viewportWindow_ ? viewportWindow_->GetCamera().GetTarget() : std::array<float, 3>{0, 1.5f, 0};
    e.sprite.enabled = true;
    e.sprite.width = 2.0f;
    e.sprite.height = 2.0f;
    e.sprite.billboard = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnSpriteComponentChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !spEnabledCheck_) return;
    e->sprite.enabled = spEnabledCheck_->isChecked();
    e->sprite.texturePath = spTexEdit_->text().toStdString();
    e->sprite.cols = std::max(1, spColsSpin_->value());
    e->sprite.rows = std::max(1, spRowsSpin_->value());
    e->sprite.fps = static_cast<float>(spFpsSpin_->value());
    e->sprite.frame = spFrameSpin_->value();
    e->sprite.width = static_cast<float>(spWidthSpin_->value());
    e->sprite.height = static_cast<float>(spHeightSpin_->value());
    e->sprite.billboard = spBillboardCheck_->isChecked();
    e->sprite.playing = spPlayingCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::OnAiComponentChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !aiEnabledCheck_) return;
    e->ai.enabled = aiEnabledCheck_->isChecked();
    e->ai.behaviorMode = static_cast<AiBehaviorMode>(std::clamp(aiBehaviorCombo_->currentIndex(), 0, 3));
    e->ai.sightRange = static_cast<float>(aiSightRangeSpin_->value());
    e->ai.sightHalfAngleDeg = static_cast<float>(aiSightAngleSpin_->value());
    e->ai.hearingRange = static_cast<float>(aiHearingRangeSpin_->value());
    e->ai.moveSpeed = static_cast<float>(aiMoveSpeedSpin_->value());
    e->ai.isStimulusSource = aiStimulusCheck_->isChecked();
    e->ai.patrolTargetName = aiPatrolTargetEdit_->text().toStdString();
    e->ai.teamId = aiTeamSpin_->value();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::PushAiDebugToViewport() {
    if (!viewportWindow_) return;
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    for (const Entity& e : scene_.Entities()) {
        if (!e.ai.enabled) continue;
        const uint32_t tid = aiSystem_.GetPerceivedTarget(e.id);
        if (tid != 0) pairs.emplace_back(e.id, tid);
    }
    std::vector<std::array<float, 4>> rings;
    for (const auto& n : aiSystem_.ActiveNoises()) {
        rings.push_back({n.position[0], n.position[1], n.position[2], n.radius});
    }
    viewportWindow_->SetAiDebugState(pairs, rings);
}

void MainWindow::OnUiElementChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !uiEnabledCheck_) return;
    e->ui.enabled = uiEnabledCheck_->isChecked();
    e->ui.type = static_cast<UiElementType>(std::clamp(uiTypeCombo_->currentData().toInt(), 0, 3));
    e->ui.x = static_cast<float>(uiXSpin_->value());
    e->ui.y = static_cast<float>(uiYSpin_->value());
    e->ui.width = static_cast<float>(uiWSpin_->value());
    e->ui.height = static_cast<float>(uiHSpin_->value());
    e->ui.text = uiTextEdit_->text().toStdString();
    e->ui.value = static_cast<float>(uiValueSpin_->value());
    e->ui.fontScale = static_cast<float>(uiFontScaleSpin_->value());
    e->ui.showInEdit = uiShowInEditCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::OnAddSplineEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot("Add Spline Path");
    Entity& e = scene_.CreateEntity("SplinePath", PrimitiveType::Empty);
    e.transform.position = {0.0f, 3.0f, 0.0f};
    e.spline.enabled = true;
    e.spline.closedLoop = true;
    e.spline.followInPlay = true;
    e.spline.orientToPath = true;
    e.spline.speed = 6.0f;
    e.spline.points = {{-8.0f, 3.0f, -8.0f}, {8.0f, 5.0f, -8.0f}, {8.0f, 3.0f, 8.0f}, {-8.0f, 5.0f, 8.0f}};
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnAddWaterEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot("Add Water Plane");
    Entity& e = scene_.CreateEntity("Water", PrimitiveType::Plane);
    e.transform.position = {0.0f, 0.5f, 0.0f};
    e.transform.scale = {60.0f, 1.0f, 60.0f};
    e.material.baseColor = {0.06f, 0.24f, 0.34f};
    e.material.roughness = 0.06f;
    e.material.metallic = 0.0f;
    e.material.planarReflective = true;
    e.material.reflectivity = 0.88f;
    e.material.isWater = true;
    e.material.waveSpeed = 1.35f;
    e.material.waveScale = 0.45f;
    e.material.waveStrength = 0.35f;
    scene_.Lighting().planarReflectionEnabled = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnBakeNavGrid() {
    NavGridConfig cfg;
    cfg.halfExtent = lastTerrainHalfExtent_;
    cfg.cellSize = 1.5f;
    cfg.maxSlope = 0.65f;
    cfg.agentRadius = 0.65f;
    cfg.heightmapPngPath = lastTerrainHeightmapPath_;
    cfg.minY = 0.0f;
    cfg.maxY = lastTerrainMaxHeight_;
    auto sceneSnap = std::make_shared<Scene>(scene_);
    auto bakedNav = std::make_shared<NavGrid>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    RunAsyncJob("Baking NavGrid",
        [sceneSnap, bakedNav, cfg, okPtr, errPtr]() {
            *okPtr = bakedNav->Bake(*sceneSnap, cfg, *errPtr);
        },
        [this, bakedNav, okPtr, errPtr]() {
            if (!*okPtr) {
                Logger::Instance().Error("NavGrid bake failed: " + *errPtr);
                QMessageBox::warning(this, "NavGrid Bake Failed", QString::fromStdString(*errPtr));
                return;
            }
            navGrid_ = std::move(*bakedNav);
            const auto& st = navGrid_.Stats();
            Logger::Instance().Info("NavGrid baked: " + std::to_string(st.width) + "x" + std::to_string(st.height) +
                " (" + std::to_string(st.walkableCells) + " walkable, " + std::to_string(st.blockedCells) + " blocked).");
        });
}

void MainWindow::BuildFilmRailDock() {
    filmRailDock_ = new QDockWidget("Film / Camera Rail", this);
    filmRailDock_->setObjectName("FilmRailDock");
    filmRailDock_->setMinimumHeight(140);

    filmRailWidget_ = new MovieMakerWidget(&scene_, viewportWindow_, this);
    if (!currentProjectDir_.empty()) {
        filmRailWidget_->SetProjectDirectory(QString::fromStdString(currentProjectDir_));
    }
    connect(filmRailWidget_, &MovieMakerWidget::entitySelectedRequested, this, [this](uint32_t eid) {
        RebuildHierarchy();
        SelectEntity(eid, true);
    });
    connect(filmRailWidget_, &MovieMakerWidget::sceneModified, this, [this]() {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(filmRailWidget_, &MovieMakerWidget::syncBusyChanged, this, [this](bool active, const QString& label) {
        if (active) {
            if (!syncBusyActive_) BeginSyncBusy(label);
            else UpdateSyncBusy(label);
        } else if (syncBusyActive_) {
            EndSyncBusy();
        }
    });

    filmRailDock_->setWidget(filmRailWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, filmRailDock_);
    if (timelineDock_) tabifyDockWidget(timelineDock_, filmRailDock_);
    else if (sceneStatsDock_) tabifyDockWidget(sceneStatsDock_, filmRailDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, filmRailDock_);
    if (fileDock_) fileDock_->raise();
}

void MainWindow::OnOpenMovieRenderQueue() {
    if (!filmRailDock_) return;
    if (filmRailWidget_) {
        filmRailWidget_->SetProjectDirectory(QString::fromStdString(currentProjectDir_));
        filmRailWidget_->SyncFromScene();
    }
    filmRailDock_->show();
    filmRailDock_->raise();
}


} // namespace Pi
