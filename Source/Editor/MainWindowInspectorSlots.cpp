#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/MaterialPreviewWidget.hpp"
#include "Editor/ProjectManager.hpp"
#include "Editor/ScriptEditorDialog.hpp"
#include "Core/AudioEngine.hpp"
#include "Core/Blueprint.hpp"
#include "Core/Logger.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/Parci.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"
#include "Core/ScriptEngine.hpp"

#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>

namespace Pi {

namespace {

QColor ArrayToQColor(const std::array<float, 3>& rgb) {
    return QColor::fromRgbF(
        std::clamp(rgb[0], 0.0f, 1.0f),
        std::clamp(rgb[1], 0.0f, 1.0f),
        std::clamp(rgb[2], 0.0f, 1.0f));
}

std::array<float, 3> QColorToArray(const QColor& c) {
    return {
        static_cast<float>(c.redF()),
        static_cast<float>(c.greenF()),
        static_cast<float>(c.blueF())
    };
}

QIcon EntityNodeIcon(const Entity& e, int size = 16) {
    if (e.camera.enabled)       return MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), size);
    if (e.light.enabled) {
        return MaterialIcons::Get(
            e.light.type == LightType::Directional ? "wb_sunny" : "light_mode",
            QColor("#facc15"), size);
    }
    if (e.sprite.enabled)       return MaterialIcons::Get("insert_photo", QColor("#4ade80"), size);
    if (e.audio.enabled)        return MaterialIcons::Get("volume_up", QColor("#c084fc"), size);
    if (e.parci.enabled)        return MaterialIcons::Get("auto_awesome", QColor("#fb923c"), size);
    if (e.vehicle.enabled)      return MaterialIcons::Get("directions_car", QColor("#f97316"), size);
    if (e.character.enabled)    return MaterialIcons::Get("person", QColor("#2dd4bf"), size);
    if (e.ui.enabled)           return MaterialIcons::Get("subtitles", QColor("#38bdf8"), size);
    if (e.spline.enabled)       return MaterialIcons::Get("timeline", QColor("#f472b6"), size);
    if (e.ai.enabled)           return MaterialIcons::Get("bug_report", QColor("#fb7185"), size);
    if (e.physics.enabled && e.physics.isSensor) {
        return MaterialIcons::Get("check_box_outline_blank", QColor("#fde047"), size);
    }
    if (e.material.isWater)     return MaterialIcons::Get("layers", QColor("#38bdf8"), size);
    if (e.primitive == PrimitiveType::Empty) {
        return MaterialIcons::Get("folder", QColor("#9ca3af"), size);
    }
    return MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), size);
}

} // namespace

void MainWindow::OnEntityNameEdited() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const std::string text = entityNameEdit_->text().trimmed().toStdString();
    if (text.empty()) {
        entityNameEdit_->setText(QString::fromStdString(entity->name));
        return;
    }
    if (text != entity->name) {
        PushUndoSnapshot();
        entity->name = text;
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RebuildHierarchy();
    }
}

void MainWindow::OnEntityVisibleToggled(bool checked) {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->visible == checked) {
        return;
    }
    entity->visible = checked;
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RebuildHierarchy();
}

void MainWindow::OnEntityPrimitiveChanged(int index) {
    if (updatingUi_ || index < 0 || index > static_cast<int>(PrimitiveType::CustomMesh)) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const auto newType = static_cast<PrimitiveType>(index);
    if (entity->primitive == newType) {
        return;
    }
    if (newType == PrimitiveType::CustomMesh && entity->meshPath.empty()) {
        RefreshInspector();
        OnImportModel();
        return;
    }
    PushUndoSnapshot();
    entity->primitive = newType;
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RebuildHierarchy();
}

void MainWindow::OnTransformChanged() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    PushUndoSnapshot();
    for (int i = 0; i < 3; ++i) {
        entity->transform.position[i] = static_cast<float>(posSpins_[i]->value());
        entity->transform.rotationDeg[i] = static_cast<float>(rotSpins_[i]->value());
        entity->transform.scale[i] = static_cast<float>(scaleSpins_[i]->value());
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMaterialColorClicked() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const QColor chosen = QColorDialog::getColor(ArrayToQColor(entity->material.baseColor), this, "Select Base Color");
    if (!chosen.isValid()) {
        return;
    }
    PushUndoSnapshot();
    entity->material.baseColor = QColorToArray(chosen);
    UpdateColorButtonStyle(baseColorBtn_, entity->material.baseColor);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnTexturePathEdited() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const std::string newPath = texturePathEdit_->text().trimmed().toStdString();
    if (newPath == entity->material.texturePath) return;
    PushUndoSnapshot();
    entity->material.texturePath = newPath;
    textureClearBtn_->setEnabled(!newPath.empty());
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnBrowseTexture() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Select PNG Texture",
        QString(),
        "PNG Images (*.png);;All Files (*.*)");
    if (path.isEmpty()) return;
    PushUndoSnapshot();
    entity->material.texturePath = path.toStdString();
    texturePathEdit_->setText(path);
    textureClearBtn_->setEnabled(true);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnClearTexture() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->material.texturePath.empty()) return;
    PushUndoSnapshot();
    entity->material.texturePath.clear();
    texturePathEdit_->clear();
    textureClearBtn_->setEnabled(false);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnRoughnessSliderChanged(int value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.roughness = std::clamp(static_cast<float>(value) / 100.0f, 0.04f, 1.0f);
    updatingUi_ = true;
    roughnessSpin_->setValue(entity->material.roughness);
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnRoughnessSpinChanged(double value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.roughness = std::clamp(static_cast<float>(value), 0.04f, 1.0f);
    updatingUi_ = true;
    roughnessSlider_->setValue(qRound(entity->material.roughness * 100.0f));
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMetallicSliderChanged(int value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.metallic = std::clamp(static_cast<float>(value) / 100.0f, 0.0f, 1.0f);
    updatingUi_ = true;
    metallicSpin_->setValue(entity->material.metallic);
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMetallicSpinChanged(double value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.metallic = std::clamp(static_cast<float>(value), 0.0f, 1.0f);
    updatingUi_ = true;
    metallicSlider_->setValue(qRound(entity->material.metallic * 100.0f));
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnPhysicsChanged() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    PushUndoSnapshot();
    entity->physics.enabled = physEnabledCheck_->isChecked();
    entity->physics.motionType = static_cast<PhysicsMotionType>(
        std::clamp(physMotionCombo_->currentIndex(), 0, 2));
    entity->physics.shapeType = static_cast<PhysicsShapeType>(
        std::clamp(physShapeCombo_->currentIndex(), 0, static_cast<int>(PhysicsShapeType::Plane)));
    entity->physics.mass = static_cast<float>(physMassSpin_->value());
    entity->physics.friction = static_cast<float>(physFrictionSpin_->value());
    entity->physics.restitution = static_cast<float>(physRestitutionSpin_->value());
    entity->physics.linearDamping = static_cast<float>(physLinearDampSpin_->value());
    entity->physics.angularDamping = static_cast<float>(physAngularDampSpin_->value());
    entity->physics.isSensor = physSensorCheck_->isChecked();
    entity->physics.gravityFactor = static_cast<float>(physGravityFactorSpin_->value());
    entity->physics.allowSleeping = physSleepCheck_->isChecked();
    entity->physics.buoyancyEnabled = physBuoyancyCheck_->isChecked();
    entity->physics.buoyancySurfaceY = static_cast<float>(physBuoyancyYSpin_->value());
    entity->physics.buoyancyFactor = static_cast<float>(physBuoyancyFactorSpin_->value());

    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RefreshInspector();
}

void MainWindow::OnVehicleChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->vehicle.enabled = vehEnabledCheck_->isChecked();
    entity->vehicle.fourWheelDrive = veh4wdCheck_->isChecked();
    entity->vehicle.driveFromInput = vehDriveInputCheck_->isChecked();
    entity->vehicle.wheelRadius = static_cast<float>(vehWheelRadiusSpin_->value());
    entity->vehicle.maxSteerAngleDeg = static_cast<float>(vehMaxSteerSpin_->value());
    entity->vehicle.maxEngineTorque = static_cast<float>(vehTorqueSpin_->value());
    entity->vehicle.maxBrakeTorque = static_cast<float>(vehBrakeSpin_->value());
    entity->vehicle.wheelEntityFL = vehWheelFLEdit_->text().trimmed().toStdString();
    entity->vehicle.wheelEntityFR = vehWheelFREdit_->text().trimmed().toStdString();
    entity->vehicle.wheelEntityRL = vehWheelRLEdit_->text().trimmed().toStdString();
    entity->vehicle.wheelEntityRR = vehWheelRREdit_->text().trimmed().toStdString();
    if (entity->vehicle.enabled) {
        entity->physics.enabled = true;
        entity->physics.motionType = PhysicsMotionType::Dynamic;
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RefreshInspector();
}

void MainWindow::OnCharacterChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->character.enabled = charEnabledCheck_->isChecked();
    entity->character.driveFromInput = charDriveInputCheck_->isChecked();
    entity->character.radius = static_cast<float>(charRadiusSpin_->value());
    entity->character.height = static_cast<float>(charHeightSpin_->value());
    entity->character.moveSpeed = static_cast<float>(charSpeedSpin_->value());
    entity->character.jumpSpeed = static_cast<float>(charJumpSpin_->value());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSoftBodyChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->softBody.enabled = softEnabledCheck_->isChecked();
    entity->softBody.gridWidth = static_cast<int>(softWidthSpin_->value());
    entity->softBody.gridHeight = static_cast<int>(softHeightSpin_->value());
    entity->softBody.cellSpacing = static_cast<float>(softSpacingSpin_->value());
    entity->softBody.pinTopCorners = softPinCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnConstraintChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->constraint.enabled = ctEnabledCheck_->isChecked();
    entity->constraint.type = static_cast<ConstraintType>(
        std::clamp(ctTypeCombo_->currentIndex(), 0, static_cast<int>(ConstraintType::SixDOF)));
    entity->constraint.targetEntityName = ctTargetEdit_->text().trimmed().toStdString();
    for (int i = 0; i < 3; ++i) {
        entity->constraint.axis[i] = static_cast<float>(ctAxisSpins_[i]->value());
    }
    entity->constraint.limitMin = static_cast<float>(ctLimitMinSpin_->value());
    entity->constraint.limitMax = static_cast<float>(ctLimitMaxSpin_->value());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnCameraComponentChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->camera.enabled = camEnabledCheck_->isChecked();
    entity->camera.isMain = camMainCheck_->isChecked();
    if (entity->camera.isMain) {
        for (Entity& other : scene_.EntitiesMutable()) {
            if (other.id != entity->id) other.camera.isMain = false;
        }
    }
    entity->camera.mode = static_cast<CameraMode>(
        std::clamp(camModeCombo_->currentIndex(), 0, static_cast<int>(CameraMode::LookAt)));
    entity->camera.fovDeg = static_cast<float>(camFovSpin_->value());
    const std::string prevTarget = entity->camera.targetEntityName;
    const std::string newTarget = camTargetCombo_->currentText().trimmed().toStdString();
    entity->camera.targetEntityName = newTarget;
    if (prevTarget.empty() && !newTarget.empty() && entity->camera.mode == CameraMode::FreeOrbit) {
        entity->camera.mode = CameraMode::LookAt;
        updatingUi_ = true;
        camModeCombo_->setCurrentIndex(static_cast<int>(CameraMode::LookAt));
        updatingUi_ = false;
    }
    for (int i = 0; i < 3; ++i) {
        entity->camera.followOffset[i] = static_cast<float>(camOffsetSpins_[i]->value());
        entity->camera.lookAtOffset[i] = static_cast<float>(camLookOffsetSpins_[i]->value());
    }
    entity->camera.smoothSpeed = static_cast<float>(camSmoothSpin_->value());
    Camera::SyncLookAtEntities(scene_);
    RefreshEntityTransformReadout();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnToggleLockViewportCamera() {
    if (!viewportWindow_) return;
    if (selectedEntityId_ != 0) {
        const uint32_t next = (viewportWindow_->LockedEntityId() == selectedEntityId_) ? 0 : selectedEntityId_;
        viewportWindow_->SetLockedEntityId(next);
    } else {
        viewportWindow_->SetLockedEntityId(0);
    }
}

void MainWindow::OnAddCameraEntity() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before modifying entities.");
        return;
    }
    PushUndoSnapshot();
    for (Entity& e : scene_.EntitiesMutable()) {
        e.camera.isMain = false;
    }
    Entity& cam = scene_.CreateEntity("Camera", PrimitiveType::Empty);
    cam.transform.position = {4.2f, 2.8f, -6.5f};
    cam.transform.rotationDeg = {16.0f, -32.0f, 0.0f};
    cam.camera.enabled = true;
    cam.camera.isMain = true;
    cam.camera.mode = CameraMode::FreeOrbit;
    cam.camera.fovDeg = 60.0f;
    cam.camera.targetEntityName.clear();
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(cam.id, true);
    Logger::Instance().Info("Added Camera entity '" + cam.name + "'.");
}

void MainWindow::OnAddLightEntity(LightType type) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before modifying entities.");
        return;
    }
    PushUndoSnapshot();
    const std::string base = std::string(LightTypeName(type)) + " Light";
    Entity& l = scene_.CreateEntity(base, PrimitiveType::Empty);
    l.light.enabled = true;
    l.light.type = type;
    if (type == LightType::Directional) {
        l.transform.position = {6.0f, 10.0f, -6.0f};
        l.transform.rotationDeg = {52.0f, 42.0f, 0.0f};
        l.light.color = {1.0f, 0.96f, 0.90f};
        l.light.intensity = 2.6f;
        l.light.castShadows = true;
    } else if (type == LightType::Point) {
        l.transform.position = {0.0f, 3.2f, 0.0f};
        l.light.color = {1.0f, 0.85f, 0.65f};
        l.light.intensity = 6.0f;
        l.light.range = 12.0f;
        l.light.castShadows = false;
    } else {
        l.transform.position = {0.0f, 5.0f, 0.0f};
        l.light.color = {0.95f, 0.98f, 1.0f};
        l.light.intensity = 10.0f;
        l.light.range = 16.0f;
        l.light.spotAngleDeg = 32.0f;
        l.light.castShadows = false;
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(l.id, true);
    Logger::Instance().Info("Added " + base + " '" + l.name + "'.");
}

void MainWindow::OnAddTriggerEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot();
    Entity& t = scene_.CreateEntity("Trigger Zone", PrimitiveType::Empty);
    t.transform.position = {0.0f, 1.0f, 0.0f};
    t.transform.scale = {2.0f, 2.0f, 2.0f};
    t.physics.enabled = true;
    t.physics.motionType = PhysicsMotionType::Static;
    t.physics.shapeType = PhysicsShapeType::Box;
    t.physics.isSensor = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(t.id, true);
    Logger::Instance().Info("Added Trigger Zone '" + t.name + "' (PhysX sensor collider).");
}

void MainWindow::OnAddAudioSourceEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot();
    Entity& a = scene_.CreateEntity("Audio Source", PrimitiveType::Empty);
    a.transform.position = {0.0f, 1.5f, 0.0f};
    a.audio.enabled = true;
    a.audio.spatial = true;
    a.audio.playOnStart = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(a.id, true);
    Logger::Instance().Info("Added 3D Audio Source '" + a.name + "'.");
}

void MainWindow::OnAddParciEmitterEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot();
    Entity& p = scene_.CreateEntity("Parci Emitter", PrimitiveType::Empty);
    p.transform.position = {0.0f, 0.4f, 0.0f};
    ParciEngine::ApplyPreset(p.parci, ParciPreset::Fire);
    p.parci.enabled = true;
    p.parci.playInEditMode = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(p.id, true);
    Logger::Instance().Info("Added Parci Particle Emitter '" + p.name + "' (Fire preset).");
}

void MainWindow::OnParciPresetChanged(int index) {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const auto preset = static_cast<ParciPreset>(std::clamp(index, 0, static_cast<int>(ParciPreset::Custom)));
    ParciEngine::ApplyPreset(e->parci, preset);
    RefreshInspector();
    if (viewportWindow_ && preset == ParciPreset::Explosion) {
        viewportWindow_->TriggerParciBurst(*e, e->parci.burstCount);
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnParciChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    ParciEmitterComponent& pc = e->parci;
    pc.enabled = parciEnabledCheck_->isChecked();
    pc.playInEditMode = parciEditPreviewCheck_->isChecked();
    pc.emitShape = static_cast<ParciEmitShape>(std::clamp(parciEmitShapeCombo_->currentIndex(), 0, 4));
    pc.particleShape = static_cast<ParciParticleShape>(std::clamp(parciParticleShapeCombo_->currentIndex(), 0, 4));
    pc.emitRate = static_cast<float>(parciRateSpin_->value());
    pc.shapeRadius = static_cast<float>(parciRadiusSpin_->value());
    pc.speedMin = static_cast<float>(parciSpeedMinSpin_->value());
    pc.speedMax = static_cast<float>(parciSpeedMaxSpin_->value());
    pc.sizeStart = static_cast<float>(parciSizeStartSpin_->value());
    pc.sizeEnd = static_cast<float>(parciSizeEndSpin_->value());
    pc.gravity = static_cast<float>(parciGravitySpin_->value());
    pc.turbulence = static_cast<float>(parciTurbulenceSpin_->value());
    pc.bounce = static_cast<float>(parciBounceSpin_->value());
    pc.stretch = static_cast<float>(parciStretchSpin_->value());
    pc.additive = parciAdditiveCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnParciBurstClicked() {
    const Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !viewportWindow_) return;
    viewportWindow_->TriggerParciBurst(*e, e->parci.burstCount);
}

void MainWindow::OnLightComponentChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    e->light.enabled = lightEnabledCheck_->isChecked();
    e->light.type = static_cast<LightType>(std::clamp(lightTypeCombo_->currentIndex(), 0, 2));
    e->light.intensity = static_cast<float>(lightIntensitySpin_->value());
    e->light.range = static_cast<float>(lightRangeSpin_->value());
    e->light.spotAngleDeg = static_cast<float>(lightSpotAngleSpin_->value());
    e->light.castShadows = lightCastShadowsCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnLightColorClicked() {
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const QColor c = QColorDialog::getColor(ArrayToQColor(e->light.color), this, "Light Color");
    if (!c.isValid()) return;
    e->light.color = QColorToArray(c);
    UpdateColorButtonStyle(lightColorBtn_, e->light.color);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSpawnRagdoll() {
    if (simState_ == SimulationState::Edit) {
        QMessageBox::information(this, "Start Simulation First", "Press Play (F5) to spawn a live PhysX ragdoll.");
        return;
    }
    if (physicsWorld_.SpawnRagdoll({0.0f, 4.0f, 0.0f})) {
        RefreshWorldControls();
    }
}

void MainWindow::OnApplyUpwardImpulse() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || simState_ == SimulationState::Edit) {
        return;
    }
    const float impulseY = std::max(1.0f, entity->physics.mass) * 6.5f;
    if (physicsWorld_.ApplyImpulse(entity->id, {0.0f, impulseY, 0.0f})) {
        Logger::Instance().Info("Applied upward impulse (" + std::to_string(impulseY) + " Ns) to '" + entity->name + "'.");
    }
}

void MainWindow::OnAudioChanged() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    PushUndoSnapshot();
    entity->audio.enabled = audioEnabledCheck_->isChecked();
    entity->audio.clipPath = audioClipEdit_->text().trimmed().toStdString();
    entity->audio.volume = static_cast<float>(audioVolumeSpin_->value());
    entity->audio.pitch = static_cast<float>(audioPitchSpin_->value());
    entity->audio.loop = audioLoopCheck_->isChecked();
    entity->audio.playOnStart = audioPlayOnStartCheck_->isChecked();
    entity->audio.spatial = audioSpatialCheck_->isChecked();
    entity->audio.minDistance = static_cast<float>(audioMinDistSpin_->value());
    entity->audio.maxDistance = static_cast<float>(std::max(audioMinDistSpin_->value() + 0.1, audioMaxDistSpin_->value()));

    audioPlayBtn_->setEnabled(audioEngine_.IsInitialized() && !entity->audio.clipPath.empty());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnBrowseAudioClip() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Select Audio Clip",
        QString(),
        "Audio Files (*.wav *.mp3 *.flac);;All Files (*.*)");
    if (path.isEmpty()) {
        return;
    }
    audioClipEdit_->setText(path);
    audioEnabledCheck_->setChecked(true);
    OnAudioChanged();
}

void MainWindow::OnPlayEntityAudio() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    std::string error;
    if (!audioEngine_.PlayEntityClip(*entity, error)) {
        QMessageBox::warning(this, "Audio Playback Failed", QString::fromStdString(error));
    }
}

void MainWindow::OnStopEntityAudio() {
    audioEngine_.StopEntityClip(selectedEntityId_);
}

void MainWindow::OnScriptChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->script.enabled = scriptEnabledCheck_->isChecked();
    entity->script.scriptPath = scriptPathEdit_->text().trimmed().toStdString();
    entity->script.runOnStart = scriptRunOnStartCheck_->isChecked();
    const ScriptLanguage sLang = ScriptEngine::DetectLanguage(entity->script.scriptPath);
    scriptEditBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptRunBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptCheckBtn_->setEnabled(sLang == ScriptLanguage::Muss);
    scriptEmitIrBtn_->setEnabled(sLang == ScriptLanguage::Muss);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RefreshScriptWatcher();
    RebuildHierarchy();
}

void MainWindow::OnBrowseScript() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Attach Script or Blueprint",
        currentProjectDir_.empty() ? QString() : QString::fromStdString(currentProjectDir_),
        "Scripts & Blueprints (*.piblueprint *.lua *.muss);;Blueprints (*.piblueprint);;Lua (*.lua);;Muss (*.muss);;All Files (*.*)");
    if (path.isEmpty()) return;
    scriptPathEdit_->setText(path);
    scriptEnabledCheck_->setChecked(true);
    OnScriptChanged();
    Logger::Instance().Info("Attached '" + path.toStdString() + "' to '" + entity->name + "'.");
}

void MainWindow::OnCreateEntityScript(ScriptLanguage lang) {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const QString ext = (lang == ScriptLanguage::Blueprint) ? ".piblueprint" : ((lang == ScriptLanguage::Muss) ? ".muss" : ".lua");
    const QString filter = (lang == ScriptLanguage::Blueprint)
        ? "Pi Blueprint (*.piblueprint)"
        : ((lang == ScriptLanguage::Muss) ? "Muss Script (*.muss)" : "Lua Script (*.lua)");
    const QString defaultName = QString::fromStdString(entity->name).toLower().replace(' ', '_') + ext;
    const QString path = QFileDialog::getSaveFileName(this, "Create New Script / Blueprint", defaultName, filter);
    if (path.isEmpty()) return;

    const std::string stdPath = path.toStdString();
    if (lang == ScriptLanguage::Blueprint) {
        const QString baseName = QFileInfo(path).completeBaseName();
        BlueprintGraph bp;
        std::string err;
        const QString tplPath = ProjectManager::StarterTemplatePath("Blueprints/starter.piblueprint");
        if (!tplPath.isEmpty() && bp.LoadFromFileOrPak(tplPath.toStdString(), err)) {
            bp.name = baseName.toStdString();
        } else {
            bp = BlueprintGraph::CreateStarterGraph(baseName.toStdString());
        }
        if (!bp.SaveToFile(stdPath, err)) {
            QMessageBox::warning(this, "Blueprint Create Failed", QString::fromStdString(err));
            return;
        }
    } else {
        std::ofstream f(stdPath, std::ios::binary | std::ios::trunc);
        if (f.is_open()) {
            const QString rel = (lang == ScriptLanguage::Muss) ? QStringLiteral("Scripts/starter.muss") : QStringLiteral("Scripts/starter.lua");
            const QString body = ProjectManager::LoadScriptTemplateFile(
                ProjectManager::StarterTemplatePath(rel),
                QString::fromStdString(entity->name));
            const QByteArray utf8 = body.toUtf8();
            f.write(utf8.constData(), utf8.size());
        }
    }

    scriptPathEdit_->setText(path);
    scriptEnabledCheck_->setChecked(true);
    OnScriptChanged();
    Logger::Instance().Info("Created and attached '" + stdPath + "' to '" + entity->name + "'.");
    OnEditEntityScript();
}

void MainWindow::OnEditEntityScript() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;
    const std::string path = scriptEngine_.ResolveScriptPath(entity->script.scriptPath);
    if (ScriptEngine::DetectLanguage(path) == ScriptLanguage::Blueprint) {
        OpenBlueprintEditor(path);
        return;
    }
    if (auto it = openScriptEditors_.find(path); it != openScriptEditors_.end() && it->second) {
        if (it->second->isMinimized()) it->second->showNormal();
        it->second->raise();
        it->second->activateWindow();
        return;
    }
    auto* editor = new ScriptEditorDialog(&scriptEngine_, entity->id, entity->name, path, nullptr);
    openScriptEditors_[path] = editor;
    editor->showMaximized();
}

void MainWindow::OnDetachEntityScript() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->script.enabled = false;
    entity->script.scriptPath.clear();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RebuildHierarchy();
    RefreshInspector();
    Logger::Instance().Info("Detached script from '" + entity->name + "'.");
}

void MainWindow::OnRunEntityScript() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;
    std::string err;
    if (!scriptEngine_.RunScriptFile(entity->script.scriptPath, err, entity->id, entity->name)) {
        QMessageBox::warning(this, "Script Execution Failed", QString::fromStdString(err));
    }
}

void MainWindow::OnCheckEntityScript() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;
    std::string out, err;
    if (!scriptEngine_.CheckMussFile(entity->script.scriptPath, out, err)) {
        QMessageBox::warning(this, "Muss FFI Check Failed", QString::fromStdString(err));
    }
}

void MainWindow::OnEmitMussIr() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;

    std::string ir, err;
    if (!scriptEngine_.EmitMussIrFile(entity->script.scriptPath, 3 /* Overboost */, ir, err)) {
        QMessageBox::warning(this, "Muss FFI Emit IR Failed", QString::fromStdString(err));
        return;
    }

    const QString savePath = QFileDialog::getSaveFileName(
        this,
        "Save LLVM IR (.ll)",
        QString::fromStdString(std::filesystem::path(entity->script.scriptPath).stem().string() + ".ll"),
        "LLVM IR (*.ll);;All Files (*.*)");
    if (savePath.isEmpty()) {
        Logger::Instance().Info(
            "[Muss FFI] Generated LLVM IR (" + std::to_string(ir.size()) + " bytes, Overboost).");
        return;
    }

    QFile f(savePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        Logger::Instance().Error("[Muss FFI] Failed to write IR file: " + savePath.toStdString());
        return;
    }
    f.write(ir.data(), static_cast<qint64>(ir.size()));
    f.close();
    Logger::Instance().Info(
        "[Muss FFI] Saved LLVM IR: " + savePath.toStdString() +
        " (" + std::to_string(ir.size()) + " bytes).");
}

void MainWindow::OnLightingChanged() {
    if (updatingUi_) return;
    LightingSettings& l = scene_.Lighting();
    l.sunAzimuthDeg = static_cast<float>(sunAzimuthSpin_->value());
    l.sunElevationDeg = static_cast<float>(sunElevationSpin_->value());
    l.sunIntensity = static_cast<float>(sunIntensitySpin_->value());
    l.ambientIntensity = static_cast<float>(ambientIntensitySpin_->value());
    l.shadowsEnabled = shadowsEnabledCheck_->isChecked();
    l.shadowStrength = static_cast<float>(shadowStrengthSpin_->value());
    l.bloomEnabled = bloomEnabledCheck_->isChecked();
    l.bloomThreshold = static_cast<float>(bloomThresholdSpin_->value());
    l.bloomIntensity = static_cast<float>(bloomIntensitySpin_->value());
    l.planarReflectionEnabled = planarReflGlobalCheck_->isChecked();
    l.acesEnabled = acesEnabledCheck_->isChecked();
    l.exposure = static_cast<float>(exposureSpin_->value());
    if (skyEnabledCheck_) l.skyEnabled = skyEnabledCheck_->isChecked();
    if (cloudsEnabledCheck_) l.cloudsEnabled = cloudsEnabledCheck_->isChecked();
    if (cloudCoverageSpin_) l.cloudCoverage = static_cast<float>(cloudCoverageSpin_->value());
    if (cloudDensitySpin_) l.cloudDensity = static_cast<float>(cloudDensitySpin_->value());
    if (cloudAltitudeSpin_) l.cloudAltitude = static_cast<float>(cloudAltitudeSpin_->value());
    if (cloudWindSpin_) l.cloudWindSpeed = static_cast<float>(cloudWindSpin_->value());
    if (ssaoEnabledCheck_) l.ssaoEnabled = ssaoEnabledCheck_->isChecked();
    if (ssaoIntensitySpin_) l.ssaoIntensity = static_cast<float>(ssaoIntensitySpin_->value());
    if (ssaoRadiusSpin_) l.ssaoRadius = static_cast<float>(ssaoRadiusSpin_->value());
    if (colorSaturationSpin_) l.colorSaturation = static_cast<float>(colorSaturationSpin_->value());
    if (colorContrastSpin_) l.colorContrast = static_cast<float>(colorContrastSpin_->value());
    if (colorTempSpin_) l.colorTemperature = static_cast<float>(colorTempSpin_->value());
    if (vignetteSpin_) l.vignetteIntensity = static_cast<float>(vignetteSpin_->value());
    if (sunShaftSpin_) l.sunShaftIntensity = static_cast<float>(sunShaftSpin_->value());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMaterialExtendedChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    e->material.normalMapPath = normalMapEdit_->text().trimmed().toStdString();
    e->material.roughnessMapPath = roughMapEdit_->text().trimmed().toStdString();
    e->material.aoMapPath = aoMapEdit_->text().trimmed().toStdString();
    e->material.emissiveIntensity = static_cast<float>(emissiveIntSpin_->value());
    e->material.noiseStrength = static_cast<float>(noiseStrSpin_->value());
    e->material.noiseScale = static_cast<float>(noiseScaleSpin_->value());
    e->material.sssStrength = static_cast<float>(sssStrSpin_->value());
    e->material.planarReflective = planarReflCheck_->isChecked();
    e->material.reflectivity = static_cast<float>(reflectivitySpin_->value());
    if (isWaterCheck_) {
        e->material.isWater = isWaterCheck_->isChecked();
        e->material.waveSpeed = static_cast<float>(waveSpeedSpin_->value());
        e->material.waveScale = static_cast<float>(waveScaleSpin_->value());
        e->material.waveStrength = static_cast<float>(waveStrengthSpin_->value());
    }
    if (materialPreview_) materialPreview_->SetMaterial(e->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnEmissiveColorClicked() {
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const QColor c = QColorDialog::getColor(ArrayToQColor(e->material.emissiveColor), this, "Emissive Color");
    if (!c.isValid()) return;
    e->material.emissiveColor = QColorToArray(c);
    UpdateColorButtonStyle(emissiveColorBtn_, e->material.emissiveColor);
    if (materialPreview_) materialPreview_->SetMaterial(e->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSssColorClicked() {
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const QColor c = QColorDialog::getColor(ArrayToQColor(e->material.sssColor), this, "Subsurface Scattering Color");
    if (!c.isValid()) return;
    e->material.sssColor = QColorToArray(c);
    UpdateColorButtonStyle(sssColorBtn_, e->material.sssColor);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSunColorClicked() {
    LightingSettings& l = scene_.Lighting();
    const QColor chosen = QColorDialog::getColor(ArrayToQColor(l.sunColor), this, "Select Sun Color");
    if (!chosen.isValid()) return;
    l.sunColor = QColorToArray(chosen);
    UpdateColorButtonStyle(sunColorBtn_, l.sunColor);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnBackgroundColorClicked() {
    LightingSettings& l = scene_.Lighting();
    const QColor chosen = QColorDialog::getColor(ArrayToQColor(l.backgroundColor), this, "Select Background Color");
    if (!chosen.isValid()) return;
    l.backgroundColor = QColorToArray(chosen);
    UpdateColorButtonStyle(bgColorBtn_, l.backgroundColor);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnGravityChanged() {
    if (updatingUi_) return;
    std::array<float, 3> g{
        static_cast<float>(gravitySpins_[0]->value()),
        static_cast<float>(gravitySpins_[1]->value()),
        static_cast<float>(gravitySpins_[2]->value())
    };
    scene_.Physics().gravity = g;
    physicsWorld_.SetGravity(g);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMasterVolumeSliderChanged(int value) {
    if (updatingUi_) return;
    const float v = std::clamp(static_cast<float>(value) / 100.0f, 0.0f, 2.0f);
    audioEngine_.SetMasterVolume(v);
    updatingUi_ = true;
    masterVolumeSpin_->setValue(v);
    updatingUi_ = false;
}

void MainWindow::OnMasterVolumeSpinChanged(double value) {
    if (updatingUi_) return;
    const float v = std::clamp(static_cast<float>(value), 0.0f, 2.0f);
    audioEngine_.SetMasterVolume(v);
    updatingUi_ = true;
    masterVolumeSlider_->setValue(qRound(v * 100.0f));
    updatingUi_ = false;
}

void MainWindow::OnPlayTestTone() {
    if (!audioEngine_.PlayTestTone(440.0f, 350)) {
        QMessageBox::warning(this, "Audio Error", "Failed to play test tone through miniaudio.");
    }
}

void MainWindow::OnStopAllAudio() {
    audioEngine_.StopAll();
    Logger::Instance().Info("Stopped all playing audio.");
}


void MainWindow::RefreshInspector() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    const bool hasEntity = (entity != nullptr);

    duplicateAction_->setEnabled(hasEntity);
    compressMeshAction_->setEnabled(hasEntity);
    deleteAction_->setEnabled(hasEntity);
    focusAction_->setEnabled(hasEntity);

    if (!hasEntity) {
        entityInspectorStack_->setCurrentIndex(0);
        UpdateSimulationUiState();
        return;
    }

    updatingUi_ = true;
    entityInspectorStack_->setCurrentIndex(1);

    entityNameEdit_->setText(QString::fromStdString(entity->name));
    if (entityTagEdit_) entityTagEdit_->setText(QString::fromStdString(entity->tag));
    if (entityParentCombo_) {
        entityParentCombo_->clear();
        entityParentCombo_->addItem(MaterialIcons::Get("folder", QColor("#9ca3af"), 14), "(Root)", 0u);
        int activeIdx = 0;
        for (const Entity& other : scene_.Entities()) {
            if (other.id == entity->id || scene_.IsDescendantOf(other.id, entity->id)) continue;
            const int row = entityParentCombo_->count();
            entityParentCombo_->addItem(EntityNodeIcon(other, 14), QString::fromStdString(other.name), other.id);
            if (other.id == entity->parentId) activeIdx = row;
        }
        entityParentCombo_->setCurrentIndex(activeIdx);
    }
    entityVisibleCheck_->setChecked(entity->visible);
    entityPrimitiveCombo_->setCurrentIndex(static_cast<int>(entity->primitive));
    const bool isCustomMesh = (entity->primitive == PrimitiveType::CustomMesh);
    entityModelPathLabel_->setVisible(isCustomMesh);
    entityModelPathEdit_->setVisible(isCustomMesh);
    entityModelPathEdit_->setText(QString::fromStdString(entity->meshPath));

    for (int i = 0; i < 3; ++i) {
        posSpins_[i]->setValue(entity->transform.position[i]);
        rotSpins_[i]->setValue(entity->transform.rotationDeg[i]);
        scaleSpins_[i]->setValue(entity->transform.scale[i]);
    }

    UpdateColorButtonStyle(baseColorBtn_, entity->material.baseColor);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (matAssetPathEdit_) matAssetPathEdit_->setText(QString::fromStdString(entity->material.materialAssetPath));
    texturePathEdit_->setText(QString::fromStdString(entity->material.texturePath));
    textureClearBtn_->setEnabled(!entity->material.texturePath.empty());
    roughnessSlider_->setValue(qRound(entity->material.roughness * 100.0f));
    roughnessSpin_->setValue(entity->material.roughness);
    metallicSlider_->setValue(qRound(entity->material.metallic * 100.0f));
    metallicSpin_->setValue(entity->material.metallic);
    normalMapEdit_->setText(QString::fromStdString(entity->material.normalMapPath));
    roughMapEdit_->setText(QString::fromStdString(entity->material.roughnessMapPath));
    aoMapEdit_->setText(QString::fromStdString(entity->material.aoMapPath));
    UpdateColorButtonStyle(emissiveColorBtn_, entity->material.emissiveColor);
    emissiveIntSpin_->setValue(entity->material.emissiveIntensity);
    noiseStrSpin_->setValue(entity->material.noiseStrength);
    noiseScaleSpin_->setValue(entity->material.noiseScale);
    UpdateColorButtonStyle(sssColorBtn_, entity->material.sssColor);
    sssStrSpin_->setValue(entity->material.sssStrength);
    planarReflCheck_->setChecked(entity->material.planarReflective);
    reflectivitySpin_->setValue(entity->material.reflectivity);
    if (isWaterCheck_) {
        isWaterCheck_->setChecked(entity->material.isWater);
        waveSpeedSpin_->setValue(entity->material.waveSpeed);
        waveScaleSpin_->setValue(entity->material.waveScale);
        waveStrengthSpin_->setValue(entity->material.waveStrength);
    }

    // Physics
    physEnabledCheck_->setChecked(entity->physics.enabled);
    physMotionCombo_->setCurrentIndex(static_cast<int>(entity->physics.motionType));
    physShapeCombo_->setCurrentIndex(static_cast<int>(entity->physics.shapeType));
    physMassSpin_->setValue(entity->physics.mass);
    physFrictionSpin_->setValue(entity->physics.friction);
    physRestitutionSpin_->setValue(entity->physics.restitution);
    physLinearDampSpin_->setValue(entity->physics.linearDamping);
    physAngularDampSpin_->setValue(entity->physics.angularDamping);
    physSensorCheck_->setChecked(entity->physics.isSensor);
    physGravityFactorSpin_->setValue(entity->physics.gravityFactor);
    physSleepCheck_->setChecked(entity->physics.allowSleeping);
    physBuoyancyCheck_->setChecked(entity->physics.buoyancyEnabled);
    physBuoyancyYSpin_->setValue(entity->physics.buoyancySurfaceY);
    physBuoyancyFactorSpin_->setValue(entity->physics.buoyancyFactor);

    const bool isDynamic = (entity->physics.motionType == PhysicsMotionType::Dynamic);
    physMotionCombo_->setEnabled(entity->physics.enabled);
    physShapeCombo_->setEnabled(entity->physics.enabled);
    physMassSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physFrictionSpin_->setEnabled(entity->physics.enabled);
    physRestitutionSpin_->setEnabled(entity->physics.enabled);
    physLinearDampSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physAngularDampSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physSensorCheck_->setEnabled(entity->physics.enabled);
    physGravityFactorSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physSleepCheck_->setEnabled(entity->physics.enabled && isDynamic);
    physBuoyancyCheck_->setEnabled(entity->physics.enabled && isDynamic);
    physBuoyancyYSpin_->setEnabled(entity->physics.enabled && isDynamic && entity->physics.buoyancyEnabled);
    physBuoyancyFactorSpin_->setEnabled(entity->physics.enabled && isDynamic && entity->physics.buoyancyEnabled);

    // Vehicle
    vehEnabledCheck_->setChecked(entity->vehicle.enabled);
    veh4wdCheck_->setChecked(entity->vehicle.fourWheelDrive);
    vehDriveInputCheck_->setChecked(entity->vehicle.driveFromInput);
    vehWheelRadiusSpin_->setValue(entity->vehicle.wheelRadius);
    vehMaxSteerSpin_->setValue(entity->vehicle.maxSteerAngleDeg);
    vehTorqueSpin_->setValue(entity->vehicle.maxEngineTorque);
    vehBrakeSpin_->setValue(entity->vehicle.maxBrakeTorque);
    vehWheelFLEdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityFL));
    vehWheelFREdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityFR));
    vehWheelRLEdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityRL));
    vehWheelRREdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityRR));

    // Character
    charEnabledCheck_->setChecked(entity->character.enabled);
    charDriveInputCheck_->setChecked(entity->character.driveFromInput);
    charRadiusSpin_->setValue(entity->character.radius);
    charHeightSpin_->setValue(entity->character.height);
    charSpeedSpin_->setValue(entity->character.moveSpeed);
    charJumpSpin_->setValue(entity->character.jumpSpeed);

    // Soft Body
    softEnabledCheck_->setChecked(entity->softBody.enabled);
    softWidthSpin_->setValue(entity->softBody.gridWidth);
    softHeightSpin_->setValue(entity->softBody.gridHeight);
    softSpacingSpin_->setValue(entity->softBody.cellSpacing);
    softPinCheck_->setChecked(entity->softBody.pinTopCorners);

    // Constraint
    ctEnabledCheck_->setChecked(entity->constraint.enabled);
    ctTypeCombo_->setCurrentIndex(static_cast<int>(entity->constraint.type));
    ctTargetEdit_->setText(QString::fromStdString(entity->constraint.targetEntityName));
    for (int i = 0; i < 3; ++i) {
        ctAxisSpins_[i]->setValue(entity->constraint.axis[i]);
    }
    ctLimitMinSpin_->setValue(entity->constraint.limitMin);
    ctLimitMaxSpin_->setValue(entity->constraint.limitMax);

    // Camera
    camEnabledCheck_->setChecked(entity->camera.enabled);
    camMainCheck_->setChecked(entity->camera.isMain);
    camModeCombo_->setCurrentIndex(static_cast<int>(entity->camera.mode));
    camFovSpin_->setValue(entity->camera.fovDeg);
    camTargetCombo_->clear();
    camTargetCombo_->addItem(QString());
    for (const Entity& other : scene_.Entities()) {
        if (other.id != entity->id && !other.name.empty()) {
            camTargetCombo_->addItem(QString::fromStdString(other.name));
        }
    }
    camTargetCombo_->setCurrentText(QString::fromStdString(entity->camera.targetEntityName));
    for (int i = 0; i < 3; ++i) {
        camOffsetSpins_[i]->setValue(entity->camera.followOffset[i]);
        camLookOffsetSpins_[i]->setValue(entity->camera.lookAtOffset[i]);
    }
    camSmoothSpin_->setValue(entity->camera.smoothSpeed);

    // Light
    lightEnabledCheck_->setChecked(entity->light.enabled);
    lightTypeCombo_->setCurrentIndex(static_cast<int>(entity->light.type));
    UpdateColorButtonStyle(lightColorBtn_, entity->light.color);
    lightIntensitySpin_->setValue(entity->light.intensity);
    lightRangeSpin_->setValue(entity->light.range);
    lightSpotAngleSpin_->setValue(entity->light.spotAngleDeg);
    lightCastShadowsCheck_->setChecked(entity->light.castShadows);

    // Audio
    audioEnabledCheck_->setChecked(entity->audio.enabled);
    audioClipEdit_->setText(QString::fromStdString(entity->audio.clipPath));
    audioVolumeSpin_->setValue(entity->audio.volume);
    audioPitchSpin_->setValue(entity->audio.pitch);
    audioLoopCheck_->setChecked(entity->audio.loop);
    audioPlayOnStartCheck_->setChecked(entity->audio.playOnStart);
    audioSpatialCheck_->setChecked(entity->audio.spatial);
    audioMinDistSpin_->setValue(entity->audio.minDistance);
    audioMaxDistSpin_->setValue(entity->audio.maxDistance);

    const bool audioReady = audioEngine_.IsInitialized() && !entity->audio.clipPath.empty();
    audioPlayBtn_->setEnabled(audioReady);
    audioStopBtn_->setEnabled(audioEngine_.IsInitialized());

    // Script (Muss / Lua)
    scriptEnabledCheck_->setChecked(entity->script.enabled);
    scriptPathEdit_->setText(QString::fromStdString(entity->script.scriptPath));
    scriptRunOnStartCheck_->setChecked(entity->script.runOnStart);
    const ScriptLanguage sLang = ScriptEngine::DetectLanguage(entity->script.scriptPath);
    scriptEditBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptRunBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptCheckBtn_->setEnabled(sLang == ScriptLanguage::Muss);
    scriptEmitIrBtn_->setEnabled(sLang == ScriptLanguage::Muss);

    if (parciEnabledCheck_) {
        const ParciEmitterComponent& pc = entity->parci;
        parciEnabledCheck_->setChecked(pc.enabled);
        parciEditPreviewCheck_->setChecked(pc.playInEditMode);
        parciPresetCombo_->setCurrentIndex(static_cast<int>(pc.preset));
        parciEmitShapeCombo_->setCurrentIndex(static_cast<int>(pc.emitShape));
        parciParticleShapeCombo_->setCurrentIndex(static_cast<int>(pc.particleShape));
        parciRateSpin_->setValue(pc.emitRate);
        parciRadiusSpin_->setValue(pc.shapeRadius);
        parciSpeedMinSpin_->setValue(pc.speedMin);
        parciSpeedMaxSpin_->setValue(pc.speedMax);
        parciSizeStartSpin_->setValue(pc.sizeStart);
        parciSizeEndSpin_->setValue(pc.sizeEnd);
        parciGravitySpin_->setValue(pc.gravity);
        parciTurbulenceSpin_->setValue(pc.turbulence);
        parciBounceSpin_->setValue(pc.bounce);
        parciStretchSpin_->setValue(pc.stretch);
        parciAdditiveCheck_->setChecked(pc.additive);
    }

    if (animEnabledCheck_) {
        animEnabledCheck_->setChecked(entity->animation.enabled);
        animClipPathEdit_->setText(QString::fromStdString(entity->animation.clipPath));
        animPlayOnStartCheck_->setChecked(entity->animation.playOnStart);
        animLoopCheck_->setChecked(entity->animation.loop);
        animSpeedSpin_->setValue(entity->animation.speed);
    }

    if (splineEnabledCheck_) {
        splineEnabledCheck_->setChecked(entity->spline.enabled);
        splineClosedCheck_->setChecked(entity->spline.closedLoop);
        splineFollowCheck_->setChecked(entity->spline.followInPlay);
        splineOrientCheck_->setChecked(entity->spline.orientToPath);
        splinePingPongCheck_->setChecked(entity->spline.pingPong);
        splineSpeedSpin_->setValue(entity->spline.speed);
        splinePointsLabel_->setText(QString("%1 points").arg(static_cast<int>(entity->spline.points.size())));
    }

    if (uiEnabledCheck_) {
        uiEnabledCheck_->setChecked(entity->ui.enabled);
        uiTypeCombo_->setCurrentIndex(std::clamp(static_cast<int>(entity->ui.type), 0, 3));
        uiXSpin_->setValue(entity->ui.x);
        uiYSpin_->setValue(entity->ui.y);
        uiWSpin_->setValue(entity->ui.width);
        uiHSpin_->setValue(entity->ui.height);
        uiTextEdit_->setText(QString::fromStdString(entity->ui.text));
        uiValueSpin_->setValue(entity->ui.value);
        uiFontScaleSpin_->setValue(entity->ui.fontScale);
        uiShowInEditCheck_->setChecked(entity->ui.showInEdit);
        auto styleBtn = [](QPushButton* btn, const std::array<float, 4>& c, const char* label) {
            const QColor qc = QColor::fromRgbF(c[0], c[1], c[2]);
            const QColor fg = (qc.lightnessF() > 0.55) ? QColor(15, 20, 28) : QColor(240, 244, 250);
            btn->setText(label);
            btn->setStyleSheet(QString("QPushButton { background: %1; color: %2; border-radius: 4px; padding: 3px 6px; }").arg(qc.name(), fg.name()));
        };
        styleBtn(uiBgColorBtn_, entity->ui.color, "BG");
        styleBtn(uiAccentColorBtn_, entity->ui.accentColor, "Accent");
    }
    if (aiEnabledCheck_) {
        aiEnabledCheck_->setChecked(entity->ai.enabled);
        aiBehaviorCombo_->setCurrentIndex(std::clamp(static_cast<int>(entity->ai.behaviorMode), 0, 3));
        aiSightRangeSpin_->setValue(entity->ai.sightRange);
        aiSightAngleSpin_->setValue(entity->ai.sightHalfAngleDeg);
        aiHearingRangeSpin_->setValue(entity->ai.hearingRange);
        aiMoveSpeedSpin_->setValue(entity->ai.moveSpeed);
        aiStimulusCheck_->setChecked(entity->ai.isStimulusSource);
        aiPatrolTargetEdit_->setText(QString::fromStdString(entity->ai.patrolTargetName));
        aiTeamSpin_->setValue(entity->ai.teamId);
    }
    if (spEnabledCheck_) {
        spEnabledCheck_->setChecked(entity->sprite.enabled);
        spTexEdit_->setText(QString::fromStdString(entity->sprite.texturePath));
        spColsSpin_->setValue(entity->sprite.cols);
        spRowsSpin_->setValue(entity->sprite.rows);
        spFpsSpin_->setValue(entity->sprite.fps);
        spFrameSpin_->setValue(entity->sprite.frame);
        spWidthSpin_->setValue(entity->sprite.width);
        spHeightSpin_->setValue(entity->sprite.height);
        spBillboardCheck_->setChecked(entity->sprite.billboard);
        spPlayingCheck_->setChecked(entity->sprite.playing);
    }

    updatingUi_ = false;
    UpdateSimulationUiState();
}

void MainWindow::RefreshLightingControls() {
    updatingUi_ = true;
    const LightingSettings& l = scene_.Lighting();
    sunAzimuthSpin_->setValue(l.sunAzimuthDeg);
    sunElevationSpin_->setValue(l.sunElevationDeg);
    if (timeOfDaySpin_) {
        timeOfDaySpin_->setValue(l.timeOfDayHours);
        dayCycleCheck_->setChecked(l.dayCycleEnabled);
        dayCycleSpeedSpin_->setValue(l.dayCycleSpeed);
    }
    sunIntensitySpin_->setValue(l.sunIntensity);
    ambientIntensitySpin_->setValue(l.ambientIntensity);
    UpdateColorButtonStyle(sunColorBtn_, l.sunColor);
    UpdateColorButtonStyle(bgColorBtn_, l.backgroundColor);
    shadowsEnabledCheck_->setChecked(l.shadowsEnabled);
    shadowStrengthSpin_->setValue(l.shadowStrength);
    bloomEnabledCheck_->setChecked(l.bloomEnabled);
    bloomThresholdSpin_->setValue(l.bloomThreshold);
    bloomIntensitySpin_->setValue(l.bloomIntensity);
    planarReflGlobalCheck_->setChecked(l.planarReflectionEnabled);
    acesEnabledCheck_->setChecked(l.acesEnabled);
    exposureSpin_->setValue(l.exposure);
    if (skyEnabledCheck_) skyEnabledCheck_->setChecked(l.skyEnabled);
    if (cloudsEnabledCheck_) cloudsEnabledCheck_->setChecked(l.cloudsEnabled);
    if (cloudCoverageSpin_) cloudCoverageSpin_->setValue(l.cloudCoverage);
    if (cloudDensitySpin_) cloudDensitySpin_->setValue(l.cloudDensity);
    if (cloudAltitudeSpin_) cloudAltitudeSpin_->setValue(l.cloudAltitude);
    if (cloudWindSpin_) cloudWindSpin_->setValue(l.cloudWindSpeed);
    if (ssaoEnabledCheck_) ssaoEnabledCheck_->setChecked(l.ssaoEnabled);
    if (ssaoIntensitySpin_) ssaoIntensitySpin_->setValue(l.ssaoIntensity);
    if (ssaoRadiusSpin_) ssaoRadiusSpin_->setValue(l.ssaoRadius);
    if (colorSaturationSpin_) colorSaturationSpin_->setValue(l.colorSaturation);
    if (colorContrastSpin_) colorContrastSpin_->setValue(l.colorContrast);
    if (colorTempSpin_) colorTempSpin_->setValue(l.colorTemperature);
    if (vignetteSpin_) vignetteSpin_->setValue(l.vignetteIntensity);
    if (sunShaftSpin_) sunShaftSpin_->setValue(l.sunShaftIntensity);
    updatingUi_ = false;
}

void MainWindow::RefreshWorldControls() {
    updatingUi_ = true;
    const auto& g = scene_.Physics().gravity;
    for (int i = 0; i < 3; ++i) {
        gravitySpins_[i]->setValue(g[i]);
    }
    if (audioEngine_.IsInitialized()) {
        const AudioDeviceInfo& info = audioEngine_.DeviceInfo();
        audioDeviceLabel_->setText(QString::fromStdString(info.name));
        audioFormatLabel_->setText(QString("%1 Hz | %2 ch").arg(info.sampleRate).arg(info.channels));
        masterVolumeSlider_->setValue(qRound(audioEngine_.MasterVolume() * 100.0f));
        masterVolumeSpin_->setValue(audioEngine_.MasterVolume());
        masterVolumeSlider_->setEnabled(true);
        masterVolumeSpin_->setEnabled(true);
        testToneBtn_->setEnabled(true);
        stopAllAudioBtn_->setEnabled(true);
    } else {
        audioDeviceLabel_->setText("Unavailable");
        audioFormatLabel_->setText("-");
        masterVolumeSlider_->setEnabled(false);
        masterVolumeSpin_->setEnabled(false);
        testToneBtn_->setEnabled(false);
        stopAllAudioBtn_->setEnabled(false);
    }
    if (worldPhysXExtraLabel_) {
        worldPhysXExtraLabel_->setText(QString("%1 veh | %2 char | %3 sb | %4 ct | %5 rag")
            .arg(physicsWorld_.VehicleCount())
            .arg(physicsWorld_.CharacterCount())
            .arg(physicsWorld_.SoftBodyCount())
            .arg(physicsWorld_.ConstraintCount())
            .arg(physicsWorld_.RagdollCount()));
    }
    if (inputStatusLabel_) {
        inputStatusLabel_->setText(inputSystem_.IsInitialized()
            ? QString::fromStdString(inputSystem_.BackendVersion())
            : QString("Unavailable"));
    }
    if (inputGamepadLabel_) {
        const uint32_t gpCount = inputSystem_.GamepadCount();
        if (gpCount > 0) {
            inputGamepadLabel_->setText(QString("%1 (%2)").arg(QString::fromStdString(inputSystem_.GetGamepad(0).name)).arg(gpCount));
        } else {
            inputGamepadLabel_->setText("None (KB/Mouse ready)");
        }
    }
    if (mussStatusLabel_) {
        mussStatusLabel_->setText(QString::fromStdString(scriptEngine_.MussFfiVersion()));
    }
    if (luaStatusLabel_) {
        luaStatusLabel_->setText(scriptEngine_.IsLuaReady() ? QString("Lua 5.4.7 (embedded)") : QString("Unavailable"));
    }
    updatingUi_ = false;
}

void MainWindow::UpdateColorButtonStyle(QPushButton* button, const std::array<float, 3>& rgb) {
    const QColor c = ArrayToQColor(rgb);
    const QColor textCol = (c.lightnessF() > 0.55) ? QColor(0x11, 0x13, 0x18) : QColor(0xf4, 0xf6, 0xf9);
    button->setText(c.name().toUpper());
    button->setStyleSheet(QString(
        "QPushButton { background-color: %1; color: %2; border: none; border-radius: 5px; font-weight: 600; }")
        .arg(c.name(), textCol.name()));
}


} // namespace Pi
