#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/ExportGameDialog.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/HistoryWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/MovieMakerDialog.hpp"
#include "Editor/ProjectManager.hpp"
#include "Editor/TimelineWidget.hpp"
#include "Core/DX12Renderer.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"
#include "Packer/Packer.hpp"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryFile>

#include <algorithm>
#include <filesystem>
#include <string>

namespace Pi {

void MainWindow::OpenProject(const ProjectInfo& project) {
    currentProjectDir_ = project.rootDir.toStdString();
    currentProjectName_ = project.name.toStdString();
    scriptEngine_.SetProjectRoot(currentProjectDir_);
    if (!project.rootDir.isEmpty()) {
        DX12Renderer::SetShaderCacheDir(
            QDir::cleanPath(QDir(project.rootDir).filePath("Compiled/ShaderCache")).toStdString());
    }
    if (!project.startupScene.isEmpty() && QFileInfo::exists(project.startupScene)) {
        OpenScenePath(project.startupScene.toStdString());
    } else {
        UpdateWindowTitle();
    }
    if (filePanel_ && !currentProjectDir_.empty()) {
        filePanel_->SetRootDirectory(QString::fromStdString(currentProjectDir_));
    }
    if (timelineWidget_ && !currentProjectDir_.empty()) {
        timelineWidget_->SetProjectDirectory(currentProjectDir_);
    }
    if (filmRailWidget_ && !currentProjectDir_.empty()) {
        filmRailWidget_->SetProjectDirectory(QString::fromStdString(currentProjectDir_));
        filmRailWidget_->SyncFromScene();
    }
    Logger::Instance().Info("Opened project: " + currentProjectName_ + " (" + currentProjectDir_ + ")");
}

bool MainWindow::ConfirmDiscardChanges() {
    if (!isDirty_) {
        return true;
    }
    const auto result = QMessageBox::question(
        this,
        "Unsaved Changes",
        "The current scene has unsaved changes. Save before continuing?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (result == QMessageBox::Cancel) {
        return false;
    }
    if (result == QMessageBox::Save) {
        OnSaveScene();
        return !isDirty_;
    }
    return true;
}

bool MainWindow::SaveSceneToPath(const std::string& path) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before saving the scene.");
        return false;
    }
    std::string error;
    if (!SceneSerializer::SaveToFile(scene_, path, error)) {
        Logger::Instance().Error(error);
        QMessageBox::critical(this, "Save Failed", QString::fromStdString(error));
        return false;
    }
    currentScenePath_ = path;
    MarkDirty(false);
    Logger::Instance().Info("Saved scene: " + path + " (" + std::to_string(scene_.Entities().size()) + " entities)");
    return true;
}

void MainWindow::PushUndoSnapshot(const std::string& label) {
    if (simState_ != SimulationState::Edit) {
        return;
    }
    SceneSnapshot snap;
    snap.entities = scene_.Entities();
    snap.nextId = scene_.NextId();
    snap.lighting = scene_.Lighting();
    snap.physics = scene_.Physics();
    snap.selectedEntityId = selectedEntityId_;
    snap.label = label.empty() ? "Scene Edit" : label;

    constexpr size_t kMaxUndo = 64;
    if (undoStack_.size() >= kMaxUndo) {
        undoStack_.erase(undoStack_.begin());
    }
    undoStack_.push_back(std::move(snap));
    redoStack_.clear();
    UpdateUndoRedoActions();
    RefreshHistoryView();
}

void MainWindow::ApplySnapshot(const SceneSnapshot& snap) {
    scene_.ReplaceContents(snap.entities, snap.nextId, snap.lighting, snap.physics);
    selectedEntityId_ = scene_.FindEntity(snap.selectedEntityId) ? snap.selectedEntityId : 0;
    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    SelectEntity(selectedEntityId_, true);
    MarkDirty(true);
    UpdateUndoRedoActions();
    RefreshHistoryView();
}

void MainWindow::UpdateUndoRedoActions() {
    const bool editable = (simState_ == SimulationState::Edit);
    if (undoAction_) undoAction_->setEnabled(editable && !undoStack_.empty());
    if (redoAction_) redoAction_->setEnabled(editable && !redoStack_.empty());
}

void MainWindow::OnUndo() {
    if (simState_ != SimulationState::Edit || undoStack_.empty()) {
        return;
    }
    SceneSnapshot current;
    current.entities = scene_.Entities();
    current.nextId = scene_.NextId();
    current.lighting = scene_.Lighting();
    current.physics = scene_.Physics();
    current.selectedEntityId = selectedEntityId_;
    redoStack_.push_back(std::move(current));

    SceneSnapshot prev = std::move(undoStack_.back());
    undoStack_.pop_back();
    ApplySnapshot(prev);
    Logger::Instance().Info("Undo applied.");
}

void MainWindow::OnRedo() {
    if (simState_ != SimulationState::Edit || redoStack_.empty()) {
        return;
    }
    SceneSnapshot current;
    current.entities = scene_.Entities();
    current.nextId = scene_.NextId();
    current.lighting = scene_.Lighting();
    current.physics = scene_.Physics();
    current.selectedEntityId = selectedEntityId_;
    undoStack_.push_back(std::move(current));

    SceneSnapshot next = std::move(redoStack_.back());
    redoStack_.pop_back();
    ApplySnapshot(next);
    Logger::Instance().Info("Redo applied.");
}

void MainWindow::UpdateHudOverlayText() {
    if (!viewportWindow_) return;
    const RenderStats& s = viewportWindow_->RendererStats();
    std::string aaTag;
    if (s.dlssMode != DlssMode::Off) {
        aaTag = std::string(" · DLSS ") + DlssModeName(s.dlssMode) +
            " (" + std::to_string(s.renderWidth) + "x" + std::to_string(s.renderHeight) + ")";
    } else if (s.msaaSamples > 1) {
        aaTag = " · " + std::to_string(s.msaaSamples) + "x MSAA";
    } else {
        aaTag = " · AA Off";
    }
    std::string header = "Pi Engine · DX12 " + s.featureLevel + aaTag;
    std::vector<std::string> lines;
    if (simState_ == SimulationState::Edit) {
        std::string editLine = "Mode: EDIT | Visible: " + std::to_string(s.visibleEntities) +
                               " | Culled: " + std::to_string(s.culledEntities) +
                               " | Tex: " + std::to_string(s.loadedTextures);
        if (viewportWindow_->LockedEntityId() != 0) {
            if (const Entity* locked = scene_.FindEntity(viewportWindow_->LockedEntityId())) {
                editLine += " | Cam Lock: " + locked->name;
            }
        }
        lines.push_back(std::move(editLine));
    } else {
        lines.push_back(
            std::string("Mode: ") + (simState_ == SimulationState::Playing ? "PLAY" : "PAUSE") +
            " | PhysX Bodies: " + std::to_string(physicsWorld_.ActiveBodyCount()) + "/" +
            std::to_string(physicsWorld_.BodyCount()) +
            " | SDL3 Pad: " + std::to_string(inputSystem_.GamepadCount()));
        if (physicsWorld_.VehicleCount() > 0) {
            for (const Entity& e : scene_.Entities()) {
                if (e.vehicle.enabled) {
                    const VehicleTelemetry vt = physicsWorld_.GetVehicleTelemetry(e.id);
                    if (vt.valid) {
                        char vbuf[160]{};
                        std::snprintf(vbuf, sizeof(vbuf), "Vehicle: %.1f km/h | Gear %d | %.0f RPM | Wheels %d/4",
                            vt.speedKmh, vt.gear, vt.engineRpm, vt.groundedWheels);
                        lines.push_back(vbuf);
                    }
                    break;
                }
            }
        }
    }
    viewportWindow_->SetHudOverlayInfo(header, std::move(lines));
}

void MainWindow::OnNewScene() {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    if (!ConfirmDiscardChanges()) {
        return;
    }
    const QString emptyTpl = ProjectManager::StarterTemplatePath("EmptyWorld/Scenes/Main.piscene");
    std::string tplErr;
    if (emptyTpl.isEmpty() || !SceneSerializer::LoadFromFile(scene_, emptyTpl.toStdString(), tplErr)) {
        scene_.ResetToDefault();
    }
    undoStack_.clear();
    redoStack_.clear();
    UpdateUndoRedoActions();
    if (viewportWindow_) {
        viewportWindow_->SetGrassEnabled(false);
        viewportWindow_->SetGrassMask("", 900.0f);
        viewportWindow_->SetGrassHeightmap("", 60.0f, 0.0f, 22.0f);
    }
    lastTerrainHeightmapPath_.clear();
    scene_.Lighting().grassEnabled = false;
    scene_.Lighting().grassHeightmapPath.clear();
    if (viewportWindow_) {
        viewportWindow_->SetLockedEntityId(0);
        viewportWindow_->SetDebugNavPath({});
    }
    currentScenePath_.clear();
    selectedEntityId_ = 0;
    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    for (const Entity& e : scene_.Entities()) {
        if (e.primitive == PrimitiveType::Cube) {
            SelectEntity(e.id, true);
            break;
        }
    }
    MarkDirty(false);
    Logger::Instance().Info("Created new default scene.");
}

void MainWindow::OnOpenScene() {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    if (!ConfirmDiscardChanges()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Open Pi Scene",
        currentProjectDir_.empty() ? QString() : QString::fromStdString(currentProjectDir_),
        "Pi Scene (*.piscene);;All Files (*.*)");
    if (path.isEmpty()) {
        return;
    }

    OpenScenePath(path.toStdString());
}

bool MainWindow::OpenScenePath(const std::string& path) {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    std::string error;
    if (!SceneSerializer::LoadFromFile(scene_, path, error)) {
        Logger::Instance().Error(error);
        QMessageBox::critical(this, "Open Failed", QString::fromStdString(error));
        return false;
    }

    currentScenePath_ = path;
    undoStack_.clear();
    redoStack_.clear();
    UpdateUndoRedoActions();
    {
        const auto& l = scene_.Lighting();
        lastTerrainHeightmapPath_ = l.grassHeightmapPath;
        lastTerrainHalfExtent_ = l.grassHalfExtent;
        lastTerrainMaxHeight_ = l.grassMaxY;
        if (viewportWindow_) {
            viewportWindow_->SetLockedEntityId(0);
            viewportWindow_->SetDebugNavPath({});
            if (l.grassEnabled) {
                if (!l.grassHeightmapPath.empty()) {
                    viewportWindow_->SetGrassHeightmap(l.grassHeightmapPath, l.grassHalfExtent, l.grassMinY, l.grassMaxY);
                }
                viewportWindow_->SetGrassEnabled(true);
            } else {
                viewportWindow_->SetGrassEnabled(false);
            }
        }
    }
    selectedEntityId_ = scene_.Entities().empty() ? 0 : scene_.Entities().front().id;
    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    SelectEntity(selectedEntityId_, true);
    MarkDirty(false);
    if (currentProjectDir_.empty()) {
        const QFileInfo fi(QString::fromStdString(currentScenePath_));
        QDir dir = fi.dir();
        if (dir.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) dir.cdUp();
        scriptEngine_.SetProjectRoot(dir.absolutePath().toStdString());
        DX12Renderer::SetShaderCacheDir(
            QDir::cleanPath(dir.filePath("Compiled/ShaderCache")).toStdString());
        if (filePanel_) {
            filePanel_->SetRootDirectory(dir.absolutePath());
        }
    } else {
        scriptEngine_.SetProjectRoot(currentProjectDir_);
    }
    RefreshScriptWatcher();
    Logger::Instance().Info("Opened scene: " + currentScenePath_ +
        " (" + std::to_string(scene_.Entities().size()) + " entities)");
    return true;
}

void MainWindow::OnSaveScene() {
    if (currentScenePath_.empty()) {
        OnSaveSceneAs();
        return;
    }
    SaveSceneToPath(currentScenePath_);
}

void MainWindow::OnSaveSceneAs() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before saving the scene.");
        return;
    }
    const QString defaultSave = !currentScenePath_.empty()
        ? QString::fromStdString(currentScenePath_)
        : (!currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Scenes/Main.piscene")
            : QString("scene.piscene"));
    const QString path = QFileDialog::getSaveFileName(
        this,
        "Save Pi Scene",
        defaultSave,
        "Pi Scene (*.piscene)");
    if (path.isEmpty()) {
        return;
    }
    SaveSceneToPath(path.toStdString());
}

void MainWindow::OnAutoSaveTimeout() {
    if (simState_ != SimulationState::Edit || !isDirty_) {
        return;
    }
    if (scene_.Entities().empty() && currentScenePath_.empty()) {
        return;
    }

    QString dirPath;
    if (!currentProjectDir_.empty()) {
        dirPath = QDir(QString::fromStdString(currentProjectDir_)).filePath("Autosaves");
    } else if (!currentScenePath_.empty()) {
        dirPath = QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Autosaves");
    } else {
        dirPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/Autosaves";
    }
    QDir().mkpath(dirPath);

    const QString stem = currentScenePath_.empty()
        ? QString("untitled")
        : QFileInfo(QString::fromStdString(currentScenePath_)).completeBaseName();
    const QString outPath = QDir(dirPath).filePath(stem + "_autosave.piscene");

    std::string err;
    if (SceneSerializer::SaveToFile(scene_, outPath.toStdString(), err)) {
        lastAutoSavePath_ = outPath.toStdString();
        QSettings("PiEngine", "Editor").setValue("autosave/lastPath", outPath);
        if (statusBar()) {
            statusBar()->showMessage(
                QString("Auto-saved at %1").arg(QDateTime::currentDateTime().toString("HH:mm:ss")),
                4000);
        }
        Logger::Instance().Info("[AutoSave] Saved recovery snapshot: " + lastAutoSavePath_);
    } else {
        Logger::Instance().Warn("[AutoSave] Failed: " + err);
    }
}

void MainWindow::OnRestoreAutoSave() {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    QString initialDir;
    if (!lastAutoSavePath_.empty()) {
        initialDir = QFileInfo(QString::fromStdString(lastAutoSavePath_)).absolutePath();
    } else if (!currentProjectDir_.empty()) {
        initialDir = QDir(QString::fromStdString(currentProjectDir_)).filePath("Autosaves");
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Restore Auto-Save Snapshot",
        initialDir,
        "Pi Scene (*.piscene);;All Files (*.*)");
    if (path.isEmpty()) return;
    if (OpenScenePath(path.toStdString())) {
        // Mark dirty so Save prompts the user to save back to the real scene path instead of overwriting the autosave.
        currentScenePath_.clear();
        MarkDirty(true);
        Logger::Instance().Info("[AutoSave] Restored snapshot: " + path.toStdString());
    }
}

void MainWindow::OnExportStandaloneGame() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before exporting the game.");
        return;
    }
    if (currentScenePath_.empty()) {
        OnSaveSceneAs();
        if (currentScenePath_.empty()) return;
    } else if (isDirty_) {
        SaveSceneToPath(currentScenePath_);
    }
    const QString title = currentProjectName_.empty()
        ? QFileInfo(QString::fromStdString(currentScenePath_)).completeBaseName()
        : QString::fromStdString(currentProjectName_);
    ExportGameDialog dlg(
        title,
        QString::fromStdString(currentScenePath_),
        QString::fromStdString(currentProjectDir_),
        this);
    dlg.exec();
}

void MainWindow::OnExportPackage() {
    const QString outPath = QFileDialog::getSaveFileName(
        this,
        "Export Pi Package",
        QString("game.pipak"),
        "Pi Package (*.pipak)");
    if (outPath.isEmpty()) {
        return;
    }

    QTemporaryFile tempFile;
    if (!tempFile.open()) {
        const std::string err = "Failed to create temporary scene file for packaging.";
        Logger::Instance().Error(err);
        QMessageBox::critical(this, "Export Failed", QString::fromStdString(err));
        return;
    }
    const std::string tempPath = tempFile.fileName().toStdString();
    tempFile.close();

    std::string error;
    if (!SceneSerializer::SaveToFile(scene_, tempPath, error)) {
        Logger::Instance().Error(error);
        QMessageBox::critical(this, "Export Failed", QString::fromStdString(error));
        return;
    }

    const std::string sceneEntryName = currentScenePath_.empty()
        ? "scenes/main.piscene"
        : ("scenes/" + std::filesystem::path(currentScenePath_).filename().string());

    const std::string outPathStd = outPath.toStdString();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    auto entriesPtr = std::make_shared<std::vector<PakEntryInfo>>();
    RunAsyncJob("Packing .pipak archive",
        [tempPath, sceneEntryName, outPathStd, okPtr, errPtr, entriesPtr]() {
            *okPtr = Packer::PackFiles({{tempPath, sceneEntryName}}, outPathStd, *errPtr);
            if (*okPtr) {
                std::string listErr;
                Packer::ListArchive(outPathStd, *entriesPtr, listErr);
            }
            std::error_code ec;
            std::filesystem::remove(tempPath, ec);
        },
        [this, outPathStd, okPtr, errPtr, entriesPtr]() {
            if (!*okPtr) {
                Logger::Instance().Error("Package export failed: " + *errPtr);
                QMessageBox::critical(this, "Export Failed", QString::fromStdString(*errPtr));
                return;
            }
            if (entriesPtr->empty()) {
                Logger::Instance().Info("Exported package: " + outPathStd);
                return;
            }
            const auto& e = entriesPtr->front();
            const char* method = (e.compression == PakCompression::ZlibDeflate) ? "zlib" : "raw";
            const double ratio = (e.uncompressedSize > 0)
                ? (100.0 * static_cast<double>(e.compressedSize) / static_cast<double>(e.uncompressedSize))
                : 100.0;
            char summary[320]{};
            std::snprintf(summary, sizeof(summary),
                "Exported package: %s (%llu -> %llu bytes, %.1f%% %s, CRC32 0x%08X)",
                outPathStd.c_str(),
                static_cast<unsigned long long>(e.uncompressedSize),
                static_cast<unsigned long long>(e.compressedSize),
                ratio, method, e.crc32);
            Logger::Instance().Info(summary);
        });
}

void MainWindow::OnSaveScreenshot() {
    const QString path = QFileDialog::getSaveFileName(
        this,
        "Save Viewport Screenshot",
        QString("pi_screenshot.png"),
        "PNG Image (*.png);;JPEG Image (*.jpg *.jpeg)");
    if (path.isEmpty()) {
        return;
    }
    if (viewportWindow_) {
        viewportWindow_->RequestScreenshot(path.toStdString());
    }
}


} // namespace Pi
