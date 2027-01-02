#include "Editor/AssetPlacementDialog.hpp"
#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/ProjectSettingsDialog.hpp"
#include "Editor/TerrainSculptDialog.hpp"
#include "Core/BuildingGenerator.hpp"
#include "Core/EnvironmentScatter.hpp"
#include "Core/Logger.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/PbrTextureGenerator.hpp"
#include "Core/Scene.hpp"
#include "Core/SplineMeshGenerator.hpp"
#include "Core/TerrainGenerator.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>
#include <string>

namespace Pi {

namespace {

QDoubleSpinBox* MakeSpin(double minVal, double maxVal, double step, int decimals = 2) {
    auto* spin = new QDoubleSpinBox();
    spin->setRange(minVal, maxVal);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->setKeyboardTracking(false);
    return spin;
}

} // namespace

void MainWindow::OnOpenTerrainSculptDialog() {
    if (!terrainSculptDialog_) {
        terrainSculptDialog_ = new TerrainSculptDialog(this);
        connect(terrainSculptDialog_, &TerrainSculptDialog::sculptModeToggled, this, [this](bool active) {
            if (active && assetPlacementDialog_ && assetPlacementDialog_->IsPlacementActive()) {
                assetPlacementDialog_->SetPlacementActive(false);
            }
            if (viewportWindow_) viewportWindow_->SetSculptModeActive(active);
        });
        connect(terrainSculptDialog_, &TerrainSculptDialog::erodeRequested, this, [this](bool hydraulic) {
            const std::string hmPath = !lastTerrainHeightmapPath_.empty()
                ? lastTerrainHeightmapPath_
                : scene_.Lighting().grassHeightmapPath;
            if (hmPath.empty()) {
                if (terrainSculptDialog_) terrainSculptDialog_->SetStatusText("Erosion failed: No active terrain heightmap.");
                return;
            }
            const std::filesystem::path hmFs(hmPath);
            std::string hmBase = hmFs.stem().string();
            const std::string suffix = "_height";
            if (hmBase.size() > suffix.size() && hmBase.compare(hmBase.size() - suffix.size(), suffix.size(), suffix) == 0) {
                hmBase.erase(hmBase.size() - suffix.size());
            }
            Entity* target = nullptr;
            for (Entity& e : scene_.EntitiesMutable()) {
                if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
                    std::filesystem::path(e.meshPath).stem().string() == hmBase) { target = &e; break; }
            }
            if (!target) {
                for (Entity& e : scene_.EntitiesMutable()) {
                    if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
                        std::filesystem::path(e.meshPath).parent_path() == hmFs.parent_path()) { target = &e; break; }
                }
            }
            if (!target || target->meshPath.empty()) {
                if (terrainSculptDialog_) terrainSculptDialog_->SetStatusText("Erosion failed: No procedural terrain entity found.");
                return;
            }
            float waterLevel = 2.5f;
            for (const Entity& e : scene_.Entities()) {
                if (e.material.isWater) { waterLevel = scene_.ComputeWorldTransform(e.id).position[1]; break; }
            }
            TerrainSculptConfig cfg;
            cfg.objPath = target->meshPath;
            cfg.albedoPath = target->material.texturePath;
            cfg.heightmapPath = hmPath;
            cfg.halfExtent = std::max(4.0f, lastTerrainHalfExtent_);
            cfg.minY = scene_.Lighting().grassMinY;
            cfg.maxY = std::max(cfg.minY + 1.0f, lastTerrainMaxHeight_);
            cfg.waterLevel = waterLevel;
            cfg.meshResolution = 96;
            const std::string entName = target->name;
            auto okPtr = std::make_shared<bool>(false);
            auto errPtr = std::make_shared<std::string>();
            RunAsyncJob(hydraulic ? "Hydraulic Erosion" : "Thermal Erosion",
                [cfg, hydraulic, okPtr, errPtr]() {
                    *okPtr = hydraulic
                        ? TerrainSculptor::ApplyHydraulicErosion(cfg, 4000u, 0.35f, 4.0f, 0.3f, 0.3f, 0.02f, 1337u, *errPtr)
                        : TerrainSculptor::ApplyThermalErosion(cfg, 8u, 0.32f, 0.3f, *errPtr);
                },
                [this, cfg, hydraulic, entName, okPtr, errPtr]() {
                    if (!*okPtr) {
                        if (terrainSculptDialog_) terrainSculptDialog_->SetStatusText(QString("Erosion failed: %1").arg(QString::fromStdString(*errPtr)));
                        return;
                    }
                    ModelLoader::ClearCache();
                    if (viewportWindow_) {
                        viewportWindow_->InvalidateMesh(cfg.objPath);
                        if (!cfg.albedoPath.empty()) viewportWindow_->InvalidateTexture(cfg.albedoPath);
                        viewportWindow_->InvalidateTexture(cfg.heightmapPath);
                        viewportWindow_->SetGrassHeightmap(cfg.heightmapPath, cfg.halfExtent, cfg.minY, cfg.maxY);
                        viewportWindow_->RequestRender();
                    }
                    MarkDirty(true);
                    if (terrainSculptDialog_) {
                        terrainSculptDialog_->SetStatusText(QString("Applied %1 erosion to %2")
                            .arg(hydraulic ? "hydraulic" : "thermal", QString::fromStdString(entName)));
                    }
                });
        });
    }
    terrainSculptDialog_->show();
    terrainSculptDialog_->raise();
    terrainSculptDialog_->activateWindow();
}

void MainWindow::OnOpenAssetPlacementDialog() {
    if (!assetPlacementDialog_) {
        assetPlacementDialog_ = new AssetPlacementDialog(this);
        connect(assetPlacementDialog_, &AssetPlacementDialog::placementModeToggled, this, [this](bool active) {
            if (active && terrainSculptDialog_ && terrainSculptDialog_->IsSculptModeActive()) {
                terrainSculptDialog_->close();
            }
            if (viewportWindow_) viewportWindow_->SetPlacementModeActive(active);
        });
    }
    assetPlacementDialog_->show();
    assetPlacementDialog_->raise();
    assetPlacementDialog_->activateWindow();
}

void MainWindow::OnGenerateBuildingDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural Building");
    auto* form = new QFormLayout(&dlg);
    auto* styleCombo = new QComboBox();
    styleCombo->addItem("Alpine Cabin", static_cast<int>(BuildingStyle::AlpineCabin));
    styleCombo->addItem("Watchtower", static_cast<int>(BuildingStyle::Watchtower));
    styleCombo->addItem("Stone Arch", static_cast<int>(BuildingStyle::StoneArch));
    styleCombo->addItem("Modern Warehouse", static_cast<int>(BuildingStyle::ModernWarehouse));
    auto* nameEdit = new QLineEdit("AlpineCabin");
    auto* wSpin = MakeSpin(2.0, 40.0, 0.5, 1); wSpin->setValue(7.0);
    auto* dSpin = MakeSpin(2.0, 40.0, 0.5, 1); dSpin->setValue(6.0);
    auto* hSpin = MakeSpin(2.4, 24.0, 0.5, 1); hSpin->setValue(4.2);
    auto* okBtn = new QPushButton("Generate");
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    form->addRow("Style", styleCombo);
    form->addRow("Name", nameEdit);
    form->addRow("Width (m)", wSpin);
    form->addRow("Depth (m)", dSpin);
    form->addRow("Height (m)", hSpin);
    form->addRow("", okBtn);
    if (dlg.exec() != QDialog::Accepted) return;

    BuildingParams bp;
    bp.name = nameEdit->text().trimmed().isEmpty() ? "Building" : nameEdit->text().trimmed().toStdString();
    bp.style = static_cast<BuildingStyle>(styleCombo->currentData().toInt());
    bp.width = static_cast<float>(wSpin->value());
    bp.depth = static_cast<float>(dSpin->value());
    bp.height = static_cast<float>(hSpin->value());
    const QString outDir = !currentProjectDir_.empty()
        ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
        : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
    auto resPtr = std::make_shared<BuildingResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    RunAsyncJob(QString("Generating %1").arg(QString::fromStdString(bp.name)),
        [bp, outDirStd, resPtr, okPtr, errPtr]() {
            *okPtr = BuildingGenerator::GenerateAndSave(bp, outDirStd, *resPtr, *errPtr);
        },
        [this, bp, resPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "Building Generation Failed", QString::fromStdString(*errPtr));
                return;
            }
            PushUndoSnapshot("Generate Building");
            ModelLoader::ClearCache();
            Entity& be = scene_.CreateEntity(bp.name, PrimitiveType::CustomMesh);
            be.transform.position = viewportWindow_ ? viewportWindow_->GetCamera().GetTarget() : std::array<float, 3>{0, 0, 0};
            be.meshPath = resPtr->meshObjPath;
            be.material.baseColor = {1.0f, 1.0f, 1.0f};
            be.material.texturePath = resPtr->albedoPngPath;
            be.material.roughness = 0.85f;
            be.physics.enabled = true;
            be.physics.motionType = PhysicsMotionType::Static;
            be.physics.shapeType = PhysicsShapeType::TriangleMesh;
            if (viewportWindow_) {
                viewportWindow_->InvalidateMesh(resPtr->meshObjPath);
                viewportWindow_->InvalidateTexture(resPtr->albedoPngPath);
            }
            MarkDirty(true);
            RebuildHierarchy();
            SelectEntity(be.id, true);
        });
}

void MainWindow::OnGenerateSplineMeshDialog() {
    const Entity* sel = scene_.FindEntity(selectedEntityId_);
    if (!sel || sel->spline.points.size() < 2) {
        QMessageBox::information(this, "Spline Required", "Select an entity with a Spline Path (>= 2 points) first.");
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural Spline Mesh");
    auto* form = new QFormLayout(&dlg);
    auto* profCombo = new QComboBox();
    profCombo->addItem("Road (Asphalt + Curbs)", static_cast<int>(SplineMeshProfile::Road));
    profCombo->addItem("Bridge (Timber + Guardrails + Piers)", static_cast<int>(SplineMeshProfile::Bridge));
    profCombo->addItem("Stone Wall (Masonry)", static_cast<int>(SplineMeshProfile::StoneWall));
    profCombo->addItem("Dirt Trail", static_cast<int>(SplineMeshProfile::DirtTrail));
    auto* widthSpin = MakeSpin(0.4, 24.0, 0.5, 2); widthSpin->setValue(5.0);
    auto* thickSpin = MakeSpin(0.15, 4.0, 0.05, 2); thickSpin->setValue(0.45);
    auto* conformCheck = new QCheckBox("Conform to Terrain Heightmap"); conformCheck->setChecked(true);
    auto* okBtn = new QPushButton("Generate");
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    form->addRow("Profile", profCombo);
    form->addRow("Width (m)", widthSpin);
    form->addRow("Thickness (m)", thickSpin);
    form->addRow("", conformCheck);
    form->addRow("", okBtn);
    if (dlg.exec() != QDialog::Accepted) return;

    SplineMeshParams mp;
    mp.name = sel->name + "_Mesh";
    mp.profile = static_cast<SplineMeshProfile>(profCombo->currentData().toInt());
    mp.width = static_cast<float>(widthSpin->value());
    mp.thickness = static_cast<float>(thickSpin->value());
    mp.conformToTerrain = conformCheck->isChecked() && mp.profile != SplineMeshProfile::Bridge;
    mp.heightmapPath = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
    mp.heightmapHalfExtent = std::max(4.0f, lastTerrainHalfExtent_);
    mp.heightMinY = scene_.Lighting().grassMinY;
    mp.heightMaxY = std::max(mp.heightMinY + 1.0f, lastTerrainMaxHeight_);

    const QString outDir = !currentProjectDir_.empty()
        ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
        : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
    auto splineSnap = sel->spline;
    auto resPtr = std::make_shared<SplineMeshResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    RunAsyncJob("Generating Spline Mesh",
        [splineSnap, mp, outDirStd, resPtr, okPtr, errPtr]() {
            *okPtr = SplineMeshGenerator::GenerateAndSave(splineSnap, mp, outDirStd, *resPtr, *errPtr);
        },
        [this, mp, resPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "Spline Mesh Failed", QString::fromStdString(*errPtr));
                return;
            }
            PushUndoSnapshot("Generate Spline Mesh");
            ModelLoader::ClearCache();
            Entity& me = scene_.CreateEntity(mp.name, PrimitiveType::CustomMesh);
            me.transform.position = {0.0f, 0.0f, 0.0f};
            me.meshPath = resPtr->meshObjPath;
            me.material.baseColor = {1.0f, 1.0f, 1.0f};
            me.material.texturePath = resPtr->albedoPngPath;
            me.material.roughness = 0.85f;
            me.physics.enabled = true;
            me.physics.motionType = PhysicsMotionType::Static;
            me.physics.shapeType = PhysicsShapeType::TriangleMesh;
            if (viewportWindow_) {
                viewportWindow_->InvalidateMesh(resPtr->meshObjPath);
                viewportWindow_->InvalidateTexture(resPtr->albedoPngPath);
            }
            MarkDirty(true);
            RebuildHierarchy();
            SelectEntity(me.id, true);
        });
}

std::vector<uint32_t> MainWindow::GetSelectedEntityIds() const {
    std::vector<uint32_t> raw;
    if (hierarchyTree_) {
        for (QTreeWidgetItem* item : hierarchyTree_->selectedItems()) {
            const uint32_t id = item->data(0, Qt::UserRole).toUInt();
            if (id != 0) raw.push_back(id);
        }
    }
    if (raw.empty() && selectedEntityId_ != 0) raw.push_back(selectedEntityId_);
    // Filter out descendants whose ancestor is also selected
    std::vector<uint32_t> top;
    for (uint32_t id : raw) {
        bool hasAnc = false;
        for (uint32_t other : raw) {
            if (other != id && scene_.IsDescendantOf(id, other)) { hasAnc = true; break; }
        }
        if (!hasAnc) top.push_back(id);
    }
    return top;
}

uint32_t MainWindow::GroupEntitiesByIds(const std::vector<uint32_t>& ids, const std::string& groupName) {
    if (ids.empty()) return 0;
    std::array<float, 3> centroid{0.0f, 0.0f, 0.0f};
    size_t validCount = 0;
    for (uint32_t id : ids) {
        if (scene_.FindEntity(id)) {
            const auto wt = scene_.ComputeWorldTransform(id);
            centroid[0] += wt.position[0];
            centroid[1] += wt.position[1];
            centroid[2] += wt.position[2];
            ++validCount;
        }
    }
    if (validCount == 0) return 0;
    centroid[0] /= static_cast<float>(validCount);
    centroid[1] /= static_cast<float>(validCount);
    centroid[2] /= static_cast<float>(validCount);

    PushUndoSnapshot("Group Entities");
    Entity& grp = scene_.CreateEntity(groupName.empty() ? "Group" : groupName, PrimitiveType::Empty);
    grp.transform.position = centroid;
    const uint32_t grpId = grp.id;
    for (uint32_t id : ids) {
        if (Entity* e = scene_.FindEntity(id)) {
            const auto wt = scene_.ComputeWorldTransform(id);
            if (scene_.SetParent(id, grpId)) {
                e->transform.position = {
                    wt.position[0] - centroid[0],
                    wt.position[1] - centroid[1],
                    wt.position[2] - centroid[2]
                };
            }
        }
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(grpId, true);
    return grpId;
}


void MainWindow::OnGenerateProceduralTerrain() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before generating terrain.");
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural Terrain");
    dlg.setMinimumWidth(380);
    auto* form = new QFormLayout(&dlg);
    auto* nameEdit = new QLineEdit("Terrain");
    auto* sizeSpin = MakeSpin(16.0, 512.0, 8.0, 0); sizeSpin->setValue(120.0);
    auto* resSpin = MakeSpin(16.0, 256.0, 16.0, 0); resSpin->setValue(96.0);
    auto* heightSpin = MakeSpin(2.0, 120.0, 2.0, 1); heightSpin->setValue(22.0);
    auto* freqSpin = MakeSpin(0.002, 0.2, 0.002, 4); freqSpin->setValue(0.022);
    auto* ridgeSpin = MakeSpin(0.0, 1.0, 0.05, 2); ridgeSpin->setValue(0.35);
    auto* seedSpin = MakeSpin(1.0, 999999.0, 1.0, 0); seedSpin->setValue(1337.0);
    form->addRow("Name", nameEdit);
    form->addRow("Size (m)", sizeSpin);
    form->addRow("Resolution", resSpin);
    form->addRow("Max Height (m)", heightSpin);
    form->addRow("Frequency", freqSpin);
    form->addRow("Ridge Weight", ridgeSpin);
    form->addRow("Seed", seedSpin);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("Generate");
    auto* cancelBtn = new QPushButton("Cancel");
    btns->addStretch(1); btns->addWidget(cancelBtn); btns->addWidget(okBtn);
    form->addRow(btns);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    TerrainParams tp;
    tp.name = nameEdit->text().trimmed().isEmpty() ? "Terrain" : nameEdit->text().trimmed().toStdString();
    tp.sizeX = tp.sizeZ = static_cast<float>(sizeSpin->value());
    tp.resolution = static_cast<uint32_t>(resSpin->value());
    tp.maxHeight = static_cast<float>(heightSpin->value());
    tp.frequency = static_cast<float>(freqSpin->value());
    tp.ridgeWeight = static_cast<float>(ridgeSpin->value());
    tp.seed = static_cast<uint32_t>(seedSpin->value());

    const QString outDir = currentProjectDir_.empty()
        ? QDir::currentPath() + "/Assets"
        : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Terrain");
    auto trPtr = std::make_shared<TerrainResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    RunAsyncJob(QString("Generating Terrain '%1'").arg(QString::fromStdString(tp.name)),
        [tp, outDirStd, trPtr, okPtr, errPtr]() {
            *okPtr = TerrainGenerator::GenerateAndSave(tp, outDirStd, *trPtr, *errPtr);
        },
        [this, tp, trPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "Terrain Error", QString::fromStdString(*errPtr));
                return;
            }
            const TerrainResult& tr = *trPtr;
            PushUndoSnapshot("Generate Terrain");
            ModelLoader::ClearCache();
            Entity& e = scene_.CreateEntity(tp.name, PrimitiveType::CustomMesh);
            e.transform.position = {0.0f, 0.0f, 0.0f};
            e.meshPath = tr.meshObjPath;
            e.material.baseColor = {1.0f, 1.0f, 1.0f};
            e.material.texturePath = tr.albedoPngPath;
            e.material.roughness = 0.85f;
            e.material.metallic = 0.0f;
            e.physics.enabled = true;
            e.physics.motionType = PhysicsMotionType::Static;
            e.physics.shapeType = PhysicsShapeType::TriangleMesh;
            lastTerrainHeightmapPath_ = tr.heightmapPngPath;
            lastTerrainHalfExtent_ = tp.sizeX * 0.5f;
            lastTerrainMaxHeight_ = tp.maxHeight;
            scene_.Lighting().grassEnabled = true;
            scene_.Lighting().grassHeightmapPath = tr.heightmapPngPath;
            scene_.Lighting().grassHalfExtent = tp.sizeX * 0.5f;
            scene_.Lighting().grassMinY = 0.0f;
            scene_.Lighting().grassMaxY = tp.maxHeight;
            if (viewportWindow_) {
                viewportWindow_->InvalidateTexture(tr.albedoPngPath);
                viewportWindow_->InvalidateTexture(tr.heightmapPngPath);
                viewportWindow_->SetGrassHeightmap(tr.heightmapPngPath, tp.sizeX * 0.5f, 0.0f, tp.maxHeight);
                viewportWindow_->SetGrassEnabled(true);
            }
            MarkDirty(true);
            if (filePanel_) filePanel_->Refresh();
            RebuildHierarchy();
            SelectEntity(e.id, true);
            OnFocusSelected();
            Logger::Instance().Info("Generated terrain '" + tp.name + "' (" +
                std::to_string(tr.vertexCount) + " verts, " + std::to_string(tr.triangleCount) + " tris).");
        });
}

void MainWindow::OnGeneratePbrTextures() {
    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural PBR Texture Set");
    dlg.setMinimumWidth(380);
    auto* form = new QFormLayout(&dlg);
    auto* presetCombo = new QComboBox();
    presetCombo->addItems({"Brick", "Concrete", "Asphalt", "WoodPlanks", "Cobblestone", "SciFiPanels", "Marble", "GrassSoil"});
    auto* nameEdit = new QLineEdit("Brick");
    auto* resCombo = new QComboBox();
    resCombo->addItem("256 x 256", 256);
    resCombo->addItem("512 x 512", 512);
    auto* seedSpin = MakeSpin(1.0, 999999.0, 1.0, 0); seedSpin->setValue(42.0);
    auto* applyCheck = new QCheckBox("Apply generated .pimat to selected entity");
    applyCheck->setChecked(selectedEntityId_ != 0);
    form->addRow("Preset", presetCombo);
    form->addRow("Name", nameEdit);
    form->addRow("Resolution", resCombo);
    form->addRow("Seed", seedSpin);
    form->addRow("", applyCheck);
    connect(presetCombo, &QComboBox::currentTextChanged, nameEdit, &QLineEdit::setText);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("Generate");
    auto* cancelBtn = new QPushButton("Cancel");
    btns->addStretch(1); btns->addWidget(cancelBtn); btns->addWidget(okBtn);
    form->addRow(btns);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    const auto preset = static_cast<PbrTexturePreset>(presetCombo->currentIndex());
    const std::string baseName = nameEdit->text().trimmed().toStdString();
    const uint32_t res = static_cast<uint32_t>(resCombo->currentData().toInt());
    const uint32_t seed = static_cast<uint32_t>(seedSpin->value());
    const QString outDir = currentProjectDir_.empty()
        ? QDir::currentPath() + "/Assets/Textures"
        : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Textures");

    auto prPtr = std::make_shared<PbrTextureResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    const bool applyToSel = applyCheck->isChecked() && selectedEntityId_ != 0;
    const uint32_t targetId = selectedEntityId_;
    RunAsyncJob(QString("Generating PBR '%1'").arg(QString::fromStdString(baseName)),
        [preset, baseName, outDirStd, res, seed, prPtr, okPtr, errPtr]() {
            *okPtr = PbrTextureGenerator::GenerateSet(preset, baseName, outDirStd, res, seed, *prPtr, *errPtr);
        },
        [this, prPtr, okPtr, errPtr, applyToSel, targetId]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "PBR Generator Error", QString::fromStdString(*errPtr));
                return;
            }
            const PbrTextureResult& pr = *prPtr;
            if (viewportWindow_) {
                viewportWindow_->InvalidateTexture(pr.albedoPath);
                viewportWindow_->InvalidateTexture(pr.normalPath);
                viewportWindow_->InvalidateTexture(pr.roughnessPath);
                viewportWindow_->InvalidateTexture(pr.aoPath);
            }
            if (applyToSel) {
                if (Entity* sel = scene_.FindEntity(targetId)) {
                    std::string applyErr;
                    PushUndoSnapshot("Apply Generated PBR Material");
                    MaterialAsset::ApplyToEntity(*sel, pr.pimatPath, applyErr);
                    if (simState_ == SimulationState::Edit) MarkDirty(true);
                    RefreshInspector();
                }
            }
            if (filePanel_) filePanel_->Refresh();
            Logger::Instance().Info("Generated PBR texture set: " + pr.pimatPath);
        });
}

void MainWindow::OnScatterProps() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before scattering props.");
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Scatter Props on Terrain");
    dlg.setMinimumWidth(420);
    auto* form = new QFormLayout(&dlg);
    auto* presetCombo = new QComboBox();
    presetCombo->addItems({"Rocks", "Pine Trees", "Crates", "Custom Mesh", "Prefab"});
    presetCombo->setCurrentIndex(1);
    auto* groupEdit = new QLineEdit("PineForest");
    auto* countSpin = MakeSpin(1.0, 400.0, 5.0, 0); countSpin->setValue(35.0);
    auto* areaSpin = MakeSpin(5.0, 400.0, 5.0, 1); areaSpin->setValue(lastTerrainHalfExtent_ * 0.90f);
    auto* spacingSpin = MakeSpin(0.5, 50.0, 0.5, 1); spacingSpin->setValue(6.5);
    auto* maxSlopeSpin = MakeSpin(0.05, 3.0, 0.05, 2); maxSlopeSpin->setValue(0.55);
    auto* scaleMinSpin = MakeSpin(0.1, 10.0, 0.05, 2); scaleMinSpin->setValue(0.85);
    auto* scaleMaxSpin = MakeSpin(0.1, 10.0, 0.05, 2); scaleMaxSpin->setValue(1.35);
    auto* seedSpin = MakeSpin(1.0, 999999.0, 1.0, 0); seedSpin->setValue(2026.0);
    auto* hmEdit = new QLineEdit(QString::fromStdString(lastTerrainHeightmapPath_));
    auto* hmRow = new QHBoxLayout();
    auto* hmBrowse = new QPushButton("PNG...");
    hmRow->addWidget(hmEdit, 1);
    hmRow->addWidget(hmBrowse);
    connect(hmBrowse, &QPushButton::clicked, &dlg, [this, hmEdit]() {
        const QString p = QFileDialog::getOpenFileName(this, "Select Heightmap PNG", {}, "PNG Images (*.png)");
        if (!p.isEmpty()) hmEdit->setText(p);
    });
    auto* tplEdit = new QLineEdit();
    auto* tplRow = new QHBoxLayout();
    auto* tplBrowse = new QPushButton("...");
    tplRow->addWidget(tplEdit, 1);
    tplRow->addWidget(tplBrowse);
    connect(tplBrowse, &QPushButton::clicked, &dlg, [this, tplEdit]() {
        const QString p = QFileDialog::getOpenFileName(this, "Select Mesh or Prefab", {}, "Assets (*.obj *.glb *.gltf *.fbx *.piprefab)");
        if (!p.isEmpty()) tplEdit->setText(p);
    });
    auto* physCheck = new QCheckBox("Attach static PhysX colliders");
    physCheck->setChecked(true);

    form->addRow("Preset", presetCombo);
    form->addRow("Group Name", groupEdit);
    form->addRow("Count", countSpin);
    form->addRow("Area Half-Extent (m)", areaSpin);
    form->addRow("Min Spacing (m)", spacingSpin);
    form->addRow("Max Slope", maxSlopeSpin);
    form->addRow("Scale Min / Max", [&]() {
        auto* w = new QWidget();
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(scaleMinSpin);
        h->addWidget(scaleMaxSpin);
        return w;
    }());
    form->addRow("Seed", seedSpin);
    form->addRow("Heightmap PNG", hmRow);
    form->addRow("Template (Mesh/Prefab)", tplRow);
    form->addRow("", physCheck);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("Scatter");
    auto* cancelBtn = new QPushButton("Cancel");
    btns->addStretch(1); btns->addWidget(cancelBtn); btns->addWidget(okBtn);
    form->addRow(btns);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    ScatterParams sp;
    sp.preset = static_cast<ScatterPreset>(presetCombo->currentIndex());
    sp.groupName = groupEdit->text().trimmed().toStdString();
    sp.count = static_cast<uint32_t>(countSpin->value());
    sp.areaHalfExtent = static_cast<float>(areaSpin->value());
    sp.minSpacing = static_cast<float>(spacingSpin->value());
    sp.maxSlope = static_cast<float>(maxSlopeSpin->value());
    sp.scaleMin = static_cast<float>(scaleMinSpin->value());
    sp.scaleMax = static_cast<float>(scaleMaxSpin->value());
    sp.seed = static_cast<uint32_t>(seedSpin->value());
    sp.heightmapPngPath = hmEdit->text().trimmed().toStdString();
    sp.heightmapHalfExtent = lastTerrainHalfExtent_;
    sp.heightMinY = 0.0f;
    sp.heightMaxY = lastTerrainMaxHeight_;
    sp.templatePath = tplEdit->text().trimmed().toStdString();
    sp.addPhysics = physCheck->isChecked();
    sp.outputDir = (currentProjectDir_.empty()
        ? QDir::currentPath() + "/Assets/Scatter"
        : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Scatter")).toStdString();

    PushUndoSnapshot("Scatter " + sp.groupName);
    ScatterResult sr;
    std::string err;
    if (!EnvironmentScatter::ScatterOnScene(scene_, sp, sr, err)) {
        QMessageBox::warning(this, "Scatter Error", QString::fromStdString(err));
        return;
    }
    MarkDirty(true);
    if (filePanel_) filePanel_->Refresh();
    RebuildHierarchy();
    SelectEntity(sr.groupEntityId, true);
    Logger::Instance().Info("Scattered " + std::to_string(sr.spawnedCount) + " instances into '" + sp.groupName + "'.");
}

void MainWindow::OnProjectSettings() {
    ProjectSettingsData cur;
    cur.displayName = currentProjectName_.empty() ? "Pi Engine Project" : currentProjectName_;
    cur.startupScene = currentScenePath_.empty() ? "" : QFileInfo(QString::fromStdString(currentScenePath_)).fileName().toStdString();
    cur.gravityY = scene_.Physics().gravity[1];
    cur.masterVolume = audioEngine_.MasterVolume();
    if (viewportWindow_) {
        cur.msaaSamples = viewportWindow_->GetMsaaSamples();
        cur.dlssMode = viewportWindow_->GetDlssMode();
    }
    ProjectSettingsDialog::LoadFromDir(currentProjectDir_, cur);

    const bool dlssOk = viewportWindow_ && viewportWindow_->IsDlssSupported();
    ProjectSettingsDialog dlg(currentProjectDir_, cur, dlssOk, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const ProjectSettingsData updated = dlg.Settings();
    std::string err;
    if (!currentProjectDir_.empty() && !ProjectSettingsDialog::SaveToDir(currentProjectDir_, updated, err)) {
        QMessageBox::warning(this, "Project Settings", QString::fromStdString(err));
    }
    if (!updated.displayName.empty()) currentProjectName_ = updated.displayName;
    scene_.Physics().gravity[1] = updated.gravityY;
    audioEngine_.SetMasterVolume(updated.masterVolume);
    if (viewportWindow_) {
        viewportWindow_->SetMsaaSamples(updated.msaaSamples);
        if (dlssOk) viewportWindow_->SetDlssMode(updated.dlssMode);
    }
    RefreshWorldControls();
    UpdateWindowTitle();
    MarkDirty(true);
    Logger::Instance().Info("Project settings applied.");
}


} // namespace Pi
