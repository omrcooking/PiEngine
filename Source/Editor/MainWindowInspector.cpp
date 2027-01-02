#include "Editor/FilePanelWidget.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/MaterialPreviewWidget.hpp"
#include "Editor/TimelineWidget.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/Parci.hpp"

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <array>
#include <functional>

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

QWidget* MakeVec3Row(
    std::array<QDoubleSpinBox*, 3>& spins,
    double minVal,
    double maxVal,
    double step,
    const std::function<void()>& onChanged) {
    auto* row = new QWidget();
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    static constexpr const char* kAxisLabels[3]{"X", "Y", "Z"};
    static constexpr const char* kAxisColors[3]{"#e05d5d", "#5cb870", "#558ee6"};

    for (int i = 0; i < 3; ++i) {
        auto* axis = new QLabel(kAxisLabels[i]);
        axis->setStyleSheet(QString("color: %1; font-weight: 600; min-width: 10px;").arg(kAxisColors[i]));
        auto* spin = MakeSpin(minVal, maxVal, step, 2);
        spins[i] = spin;
        QObject::connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            [onChanged](double) { onChanged(); });
        layout->addWidget(axis);
        layout->addWidget(spin, 1);
    }
    return row;
}

const char* SimStateLabel(SimulationState state) {
    switch (state) {
    case SimulationState::Edit:    return "Edit";
    case SimulationState::Playing: return "Playing";
    case SimulationState::Paused:  return "Paused";
    default:                       return "Edit";
    }
}

} // namespace

void MainWindow::BuildInspectorDock() {
    inspectorDock_ = new QDockWidget("Details", this);
    inspectorDock_->setObjectName("InspectorDock");
    inspectorDock_->setMinimumWidth(360);

    auto* tabs = new QTabWidget();

    // --- Tab 1: Entity ---
    auto* entityScroll = new QScrollArea();
    entityScroll->setWidgetResizable(true);
    entityInspectorStack_ = new QStackedWidget();

    auto* emptyPage = new QWidget();
    auto* emptyLayout = new QVBoxLayout(emptyPage);
    emptyLayout->setContentsMargins(12, 16, 12, 12);
    auto* hintLabel = new QLabel("Select an entity in the Hierarchy or click one in the viewport.");
    hintLabel->setWordWrap(true);
    hintLabel->setStyleSheet("color: #9aa3b2;");
    emptyLayout->addWidget(hintLabel);
    emptyLayout->addStretch(1);
    entityInspectorStack_->addWidget(emptyPage);

    auto* detailPage = new QWidget();
    auto* detailLayout = new QVBoxLayout(detailPage);
    detailLayout->setContentsMargins(8, 8, 8, 8);
    detailLayout->setSpacing(8);

    // Identity
    auto* identityGroup = new QGroupBox("Entity");
    auto* identityForm = new QFormLayout(identityGroup);
    entityNameEdit_ = new QLineEdit();
    entityTagEdit_ = new QLineEdit();
    entityTagEdit_->setPlaceholderText("e.g. Player, Enemy, Prop");
    auto* parentRow = new QHBoxLayout();
    parentRow->setContentsMargins(0, 0, 0, 0);
    parentRow->setSpacing(4);
    entityParentCombo_ = new QComboBox();
    entityParentCombo_->setToolTip("Assign parent entity (this entity becomes its child)");
    auto* addChildQuickBtn = new QPushButton("+ Child");
    addChildQuickBtn->setIcon(MaterialIcons::Get("subdirectory_arrow_right", QColor("#e4e7ec"), 14));
    addChildQuickBtn->setIconSize(QSize(14, 14));
    addChildQuickBtn->setFixedHeight(24);
    addChildQuickBtn->setToolTip("Create a new child entity under this entity");
    parentRow->addWidget(entityParentCombo_, 1);
    parentRow->addWidget(addChildQuickBtn);
    connect(addChildQuickBtn, &QPushButton::clicked, this, [this]() {
        if (simState_ != SimulationState::Edit || selectedEntityId_ == 0) return;
        PushUndoSnapshot("Add Child");
        const uint32_t parentId = selectedEntityId_;
        Entity& ch = scene_.CreateEntity("Child", PrimitiveType::Empty);
        scene_.SetParent(ch.id, parentId);
        ch.transform.position = {0.0f, 0.0f, 0.0f};
        MarkDirty(true);
        RebuildHierarchy();
        SelectEntity(ch.id, true);
    });
    connect(entityParentCombo_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (updatingUi_ || simState_ != SimulationState::Edit || selectedEntityId_ == 0 || idx < 0) return;
        const uint32_t newParentId = entityParentCombo_->itemData(idx).toUInt();
        Entity* sel = scene_.FindEntity(selectedEntityId_);
        if (!sel || sel->parentId == newParentId) return;
        PushUndoSnapshot("Reparent Entity");
        if (scene_.SetParent(sel->id, newParentId)) {
            MarkDirty(true);
            RebuildHierarchy();
            RefreshInspector();
        }
    });
    entityVisibleCheck_ = new QCheckBox("Visible");
    entityPrimitiveCombo_ = new QComboBox();
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Cube");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Sphere");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Pyramid");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Plane");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 14), "Custom Mesh");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Capsule");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Cylinder");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("folder", QColor("#9ca3af"), 14), "Empty");
    entityModelPathLabel_ = new QLabel("Model");
    entityModelPathEdit_ = new QLineEdit();
    entityModelPathEdit_->setReadOnly(true);
    identityForm->addRow("Name", entityNameEdit_);
    identityForm->addRow("Tag", entityTagEdit_);
    identityForm->addRow("Parent", parentRow);
    identityForm->addRow("State", entityVisibleCheck_);
    identityForm->addRow("Mesh", entityPrimitiveCombo_);
    identityForm->addRow(entityModelPathLabel_, entityModelPathEdit_);
    detailLayout->addWidget(identityGroup);

    connect(entityNameEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnEntityNameEdited);
    connect(entityTagEdit_, &QLineEdit::editingFinished, this, [this]() {
        if (updatingUi_) return;
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            const std::string t = entityTagEdit_->text().trimmed().toStdString();
            if (t != e->tag) {
                e->tag = t;
                if (simState_ == SimulationState::Edit) MarkDirty(true);
                RebuildHierarchy();
            }
        }
    });
    connect(entityVisibleCheck_, &QCheckBox::toggled, this, &MainWindow::OnEntityVisibleToggled);
    connect(entityPrimitiveCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, &MainWindow::OnEntityPrimitiveChanged);

    // Transform
    auto* transformGroup = new QGroupBox("Transform");
    auto* transformForm = new QFormLayout(transformGroup);
    auto transformCb = [this]() { OnTransformChanged(); };
    transformForm->addRow("Position", MakeVec3Row(posSpins_, -1000.0, 1000.0, 0.1, transformCb));
    transformForm->addRow("Rotation", MakeVec3Row(rotSpins_, -3600.0, 3600.0, 1.0, transformCb));
    transformForm->addRow("Scale", MakeVec3Row(scaleSpins_, 0.01, 100.0, 0.1, transformCb));
    detailLayout->addWidget(transformGroup);

    // Material
    auto* materialGroup = new QGroupBox("Material");
    auto* matForm = new QFormLayout(materialGroup);

    auto* matAssetRow = new QWidget();
    auto* matAssetHl = new QHBoxLayout(matAssetRow);
    matAssetHl->setContentsMargins(0, 0, 0, 0);
    matAssetHl->setSpacing(4);
    matAssetPathEdit_ = new QLineEdit();
    matAssetPathEdit_->setPlaceholderText(".pimat asset");
    matAssetLoadBtn_ = new QPushButton("Load");
    matAssetSaveBtn_ = new QPushButton("Save");
    matAssetHl->addWidget(matAssetPathEdit_, 1);
    matAssetHl->addWidget(matAssetLoadBtn_);
    matAssetHl->addWidget(matAssetSaveBtn_);
    matForm->addRow("Asset", matAssetRow);

    connect(matAssetLoadBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const QString startDir = currentProjectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(currentProjectDir_)).filePath("Materials");
        const QString path = QFileDialog::getOpenFileName(this, "Load Material Asset", startDir, "Pi Material (*.pimat)");
        if (path.isEmpty()) return;
        PushUndoSnapshot();
        std::string err;
        if (!MaterialAsset::ApplyToEntity(*e, QDir::cleanPath(path).toStdString(), err)) {
            QMessageBox::warning(this, "Load Material", QString::fromStdString(err));
            return;
        }
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RefreshInspector();
    });
    connect(matAssetSaveBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        QString startDir = currentProjectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(currentProjectDir_)).filePath("Materials");
        QDir().mkpath(startDir);
        QString defPath = QDir(startDir).filePath(QString::fromStdString(e->name) + ".pimat");
        QString path = QFileDialog::getSaveFileName(this, "Save Material Asset", defPath, "Pi Material (*.pimat)");
        if (path.isEmpty()) return;
        if (!path.endsWith(".pimat", Qt::CaseInsensitive)) path += ".pimat";
        std::string err;
        if (!MaterialAsset::SaveToFile(e->material, QDir::cleanPath(path).toStdString(), err)) {
            QMessageBox::warning(this, "Save Material", QString::fromStdString(err));
            return;
        }
        e->material.materialAssetPath = QDir::cleanPath(path).toStdString();
        if (filePanel_) filePanel_->Refresh();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RefreshInspector();
    });

    auto* matPreviewRow = new QWidget();
    auto* matPreviewLayout = new QHBoxLayout(matPreviewRow);
    matPreviewLayout->setContentsMargins(0, 0, 0, 0);
    matPreviewLayout->setSpacing(10);
    materialPreview_ = new MaterialPreviewWidget();
    materialPreview_->setFixedSize(112, 112);
    auto* openMatViewerBtn = new QPushButton(MaterialIcons::Get("visibility", QColor("#eef0f3"), 16), " Open Material Viewer");
    openMatViewerBtn->setMinimumHeight(30);
    connect(openMatViewerBtn, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        MaterialViewerDialog dlg(e->material, QString::fromStdString(currentProjectDir_), QString::fromStdString(e->material.materialAssetPath), this);
        connect(&dlg, &MaterialViewerDialog::materialChanged, this, [this, id = e->id](const MaterialComponent& updated) {
            if (Entity* cur = scene_.FindEntity(id)) {
                cur->material = updated;
                if (materialPreview_) materialPreview_->SetMaterial(cur->material, QString::fromStdString(currentProjectDir_));
            }
        });
        const MaterialComponent prev = e->material;
        if (dlg.exec() == QDialog::Accepted && dlg.ApplyRequested()) {
            PushUndoSnapshot();
            e->material = dlg.ResultMaterial();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
        } else {
            e->material = prev;
            if (materialPreview_) materialPreview_->SetMaterial(prev, QString::fromStdString(currentProjectDir_));
        }
    });
    auto* matPreviewMeta = new QVBoxLayout();
    matPreviewMeta->setSpacing(6);
    auto* matHint = new QLabel("Drag sphere to orbit light.\nLive GGX PBR + ACES preview.");
    matHint->setStyleSheet("color: #8a92a0; font-size: 11px;");
    matPreviewMeta->addWidget(openMatViewerBtn);
    matPreviewMeta->addWidget(matHint);
    matPreviewMeta->addStretch(1);
    matPreviewLayout->addWidget(materialPreview_);
    matPreviewLayout->addLayout(matPreviewMeta, 1);
    matForm->addRow("Preview", matPreviewRow);

    baseColorBtn_ = new QPushButton();
    baseColorBtn_->setFixedHeight(24);
    connect(baseColorBtn_, &QPushButton::clicked, this, &MainWindow::OnMaterialColorClicked);
    matForm->addRow("Base Color", baseColorBtn_);

    auto* texRow = new QWidget();
    auto* texLayout = new QHBoxLayout(texRow);
    texLayout->setContentsMargins(0, 0, 0, 0);
    texLayout->setSpacing(4);
    texturePathEdit_ = new QLineEdit();
    textureBrowseBtn_ = new QPushButton("PNG...");
    textureClearBtn_ = new QPushButton("Clear");
    texLayout->addWidget(texturePathEdit_, 1);
    texLayout->addWidget(textureBrowseBtn_);
    texLayout->addWidget(textureClearBtn_);
    matForm->addRow("Texture", texRow);

    connect(texturePathEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnTexturePathEdited);
    connect(textureBrowseBtn_, &QPushButton::clicked, this, &MainWindow::OnBrowseTexture);
    connect(textureClearBtn_, &QPushButton::clicked, this, &MainWindow::OnClearTexture);

    auto makeFactorRow = [](QSlider*& slider, QDoubleSpinBox*& spin, double minVal) {
        auto* row = new QWidget();
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(6);
        slider = new QSlider(Qt::Horizontal);
        slider->setRange(static_cast<int>(minVal * 100.0), 100);
        spin = MakeSpin(minVal, 1.0, 0.02, 2);
        spin->setFixedWidth(56);
        hl->addWidget(slider, 1);
        hl->addWidget(spin);
        return row;
    };

    matForm->addRow("Roughness", makeFactorRow(roughnessSlider_, roughnessSpin_, 0.04));
    matForm->addRow("Metallic", makeFactorRow(metallicSlider_, metallicSpin_, 0.0));

    auto makeMapRow = [this](QLineEdit*& edit) {
        auto* row = new QWidget();
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(4);
        edit = new QLineEdit();
        auto* btn = new QPushButton("PNG...");
        connect(edit, &QLineEdit::editingFinished, this, &MainWindow::OnMaterialExtendedChanged);
        connect(btn, &QPushButton::clicked, this, [this, edit]() {
            const QString p = QFileDialog::getOpenFileName(this, "Select PNG Map", QString(), "PNG Image (*.png)");
            if (!p.isEmpty()) { edit->setText(p); OnMaterialExtendedChanged(); }
        });
        hl->addWidget(edit, 1);
        hl->addWidget(btn);
        return row;
    };

    matForm->addRow("Normal Map", makeMapRow(normalMapEdit_));
    matForm->addRow("Rough Map", makeMapRow(roughMapEdit_));
    matForm->addRow("AO Map", makeMapRow(aoMapEdit_));

    emissiveColorBtn_ = new QPushButton();
    emissiveColorBtn_->setFixedHeight(22);
    emissiveIntSpin_ = MakeSpin(0.0, 20.0, 0.1, 2);
    noiseStrSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    noiseScaleSpin_ = MakeSpin(0.1, 50.0, 0.5, 1);
    sssColorBtn_ = new QPushButton();
    sssColorBtn_->setFixedHeight(22);
    sssStrSpin_ = MakeSpin(0.0, 3.0, 0.05, 2);
    planarReflCheck_ = new QCheckBox("Reflective Plane");
    reflectivitySpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    isWaterCheck_ = new QCheckBox("Animated Water");
    waveSpeedSpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    waveScaleSpin_ = MakeSpin(0.02, 5.0, 0.05, 2);
    waveStrengthSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);

    matForm->addRow("Emissive", emissiveColorBtn_);
    matForm->addRow("Emissive Int", emissiveIntSpin_);
    matForm->addRow("Noise Str", noiseStrSpin_);
    matForm->addRow("Noise Scale", noiseScaleSpin_);
    matForm->addRow("SSS Color", sssColorBtn_);
    matForm->addRow("SSS Strength", sssStrSpin_);
    matForm->addRow("Planar Refl", planarReflCheck_);
    matForm->addRow("Reflectivity", reflectivitySpin_);
    matForm->addRow("Water", isWaterCheck_);
    matForm->addRow("Wave Speed", waveSpeedSpin_);
    matForm->addRow("Wave Scale", waveScaleSpin_);
    matForm->addRow("Wave Strength", waveStrengthSpin_);
    detailLayout->addWidget(materialGroup);

    connect(emissiveColorBtn_, &QPushButton::clicked, this, &MainWindow::OnEmissiveColorClicked);
    connect(sssColorBtn_, &QPushButton::clicked, this, &MainWindow::OnSssColorClicked);
    connect(emissiveIntSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(noiseStrSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(noiseScaleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(sssStrSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(planarReflCheck_, &QCheckBox::toggled, this, &MainWindow::OnMaterialExtendedChanged);
    connect(reflectivitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(isWaterCheck_, &QCheckBox::toggled, this, &MainWindow::OnMaterialExtendedChanged);
    connect(waveSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(waveScaleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(waveStrengthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);

    connect(roughnessSlider_, &QSlider::valueChanged, this, &MainWindow::OnRoughnessSliderChanged);
    connect(roughnessSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnRoughnessSpinChanged);
    connect(metallicSlider_, &QSlider::valueChanged, this, &MainWindow::OnMetallicSliderChanged);
    connect(metallicSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMetallicSpinChanged);

    // Physics (NVIDIA PhysX 5)
    auto* physicsGroup = new QGroupBox("Physics (NVIDIA PhysX 5)");
    auto* physForm = new QFormLayout(physicsGroup);
    physEnabledCheck_ = new QCheckBox("Enabled");
    physMotionCombo_ = new QComboBox();
    physMotionCombo_->addItems({"Static", "Kinematic", "Dynamic"});
    physMassSpin_ = MakeSpin(0.01, 10000.0, 0.25, 2);
    physFrictionSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    physRestitutionSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    physLinearDampSpin_ = MakeSpin(0.0, 10.0, 0.02, 2);
    physAngularDampSpin_ = MakeSpin(0.0, 10.0, 0.02, 2);
    physShapeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(PhysicsShapeType::Plane); ++i) {
        physShapeCombo_->addItem(PhysicsShapeTypeName(static_cast<PhysicsShapeType>(i)));
    }
    physSensorCheck_ = new QCheckBox("Sensor (Trigger)");
    physGravityFactorSpin_ = MakeSpin(-5.0, 5.0, 0.1, 2);
    physSleepCheck_ = new QCheckBox("Allow Sleeping");
    physBuoyancyCheck_ = new QCheckBox("Buoyancy");
    physBuoyancyYSpin_ = MakeSpin(-100.0, 100.0, 0.1, 2);
    physBuoyancyFactorSpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    physImpulseBtn_ = new QPushButton("Apply Impulse +Y");

    physForm->addRow("Rigid Body", physEnabledCheck_);
    physForm->addRow("Motion", physMotionCombo_);
    physForm->addRow("Shape", physShapeCombo_);
    physForm->addRow("Mass (kg)", physMassSpin_);
    physForm->addRow("Friction", physFrictionSpin_);
    physForm->addRow("Restitution", physRestitutionSpin_);
    physForm->addRow("Linear Damp", physLinearDampSpin_);
    physForm->addRow("Angular Damp", physAngularDampSpin_);
    physForm->addRow("Gravity Scale", physGravityFactorSpin_);
    physForm->addRow("Flags", physSensorCheck_);
    physForm->addRow("Sleep", physSleepCheck_);
    physForm->addRow("Water", physBuoyancyCheck_);
    physForm->addRow("Water Y", physBuoyancyYSpin_);
    physForm->addRow("Buoyancy", physBuoyancyFactorSpin_);
    physForm->addRow(physImpulseBtn_);
    detailLayout->addWidget(physicsGroup);

    connect(physEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physMotionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physShapeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physMassSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physFrictionSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physRestitutionSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physLinearDampSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physAngularDampSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physSensorCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physGravityFactorSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physSleepCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physBuoyancyCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physBuoyancyYSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physBuoyancyFactorSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physImpulseBtn_, &QPushButton::clicked, this, &MainWindow::OnApplyUpwardImpulse);

    // Vehicle (NVIDIA PhysX 5)
    auto* vehGroup = new QGroupBox("Vehicle (PhysX Wheeled)");
    auto* vehForm = new QFormLayout(vehGroup);
    vehEnabledCheck_ = new QCheckBox("Enabled");
    veh4wdCheck_ = new QCheckBox("4WD");
    vehDriveInputCheck_ = new QCheckBox("Drive w/ SDL3 Input");
    vehWheelRadiusSpin_ = MakeSpin(0.1, 2.0, 0.02, 2);
    vehMaxSteerSpin_ = MakeSpin(5.0, 60.0, 1.0, 1);
    vehTorqueSpin_ = MakeSpin(50.0, 5000.0, 25.0, 0);
    vehBrakeSpin_ = MakeSpin(100.0, 10000.0, 50.0, 0);
    vehWheelFLEdit_ = new QLineEdit();
    vehWheelFREdit_ = new QLineEdit();
    vehWheelRLEdit_ = new QLineEdit();
    vehWheelRREdit_ = new QLineEdit();
    vehForm->addRow("Vehicle", vehEnabledCheck_);
    vehForm->addRow("Drivetrain", veh4wdCheck_);
    vehForm->addRow("Input", vehDriveInputCheck_);
    vehForm->addRow("Wheel R", vehWheelRadiusSpin_);
    vehForm->addRow("Max Steer", vehMaxSteerSpin_);
    vehForm->addRow("Torque", vehTorqueSpin_);
    vehForm->addRow("Brake", vehBrakeSpin_);
    vehForm->addRow("Wheel FL", vehWheelFLEdit_);
    vehForm->addRow("Wheel FR", vehWheelFREdit_);
    vehForm->addRow("Wheel RL", vehWheelRLEdit_);
    vehForm->addRow("Wheel RR", vehWheelRREdit_);
    detailLayout->addWidget(vehGroup);

    connect(vehEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnVehicleChanged);
    connect(veh4wdCheck_, &QCheckBox::toggled, this, &MainWindow::OnVehicleChanged);
    connect(vehDriveInputCheck_, &QCheckBox::toggled, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehMaxSteerSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehTorqueSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehBrakeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehWheelFLEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelFREdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelRLEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelRREdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);

    // Character (NVIDIA PhysX 5)
    auto* charGroup = new QGroupBox("Character (PhysX Controller)");
    auto* charForm = new QFormLayout(charGroup);
    charEnabledCheck_ = new QCheckBox("Enabled");
    charDriveInputCheck_ = new QCheckBox("Drive w/ SDL3 Input");
    charRadiusSpin_ = MakeSpin(0.1, 2.0, 0.05, 2);
    charHeightSpin_ = MakeSpin(0.5, 4.0, 0.1, 2);
    charSpeedSpin_ = MakeSpin(0.5, 30.0, 0.5, 1);
    charJumpSpin_ = MakeSpin(0.5, 25.0, 0.5, 1);
    charForm->addRow("Character", charEnabledCheck_);
    charForm->addRow("Input", charDriveInputCheck_);
    charForm->addRow("Radius", charRadiusSpin_);
    charForm->addRow("Height", charHeightSpin_);
    charForm->addRow("Speed", charSpeedSpin_);
    charForm->addRow("Jump", charJumpSpin_);
    detailLayout->addWidget(charGroup);

    connect(charEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnCharacterChanged);
    connect(charDriveInputCheck_, &QCheckBox::toggled, this, &MainWindow::OnCharacterChanged);
    connect(charRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);
    connect(charHeightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);
    connect(charSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);
    connect(charJumpSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);

    // Soft Body (PhysX Cloth)
    auto* softGroup = new QGroupBox("Soft Body (PhysX Cloth)");
    auto* softForm = new QFormLayout(softGroup);
    softEnabledCheck_ = new QCheckBox("Enabled");
    softWidthSpin_ = MakeSpin(2.0, 16.0, 1.0, 0);
    softHeightSpin_ = MakeSpin(2.0, 16.0, 1.0, 0);
    softSpacingSpin_ = MakeSpin(0.05, 2.0, 0.05, 2);
    softPinCheck_ = new QCheckBox("Pin Top Corners");
    softForm->addRow("Soft Body", softEnabledCheck_);
    softForm->addRow("Grid W", softWidthSpin_);
    softForm->addRow("Grid H", softHeightSpin_);
    softForm->addRow("Spacing", softSpacingSpin_);
    softForm->addRow("Anchor", softPinCheck_);
    detailLayout->addWidget(softGroup);

    connect(softEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnSoftBodyChanged);
    connect(softWidthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSoftBodyChanged);
    connect(softHeightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSoftBodyChanged);
    connect(softSpacingSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSoftBodyChanged);
    connect(softPinCheck_, &QCheckBox::toggled, this, &MainWindow::OnSoftBodyChanged);

    // Constraint (NVIDIA PhysX 5)
    auto* ctGroup = new QGroupBox("Constraint (PhysX)");
    auto* ctForm = new QFormLayout(ctGroup);
    ctEnabledCheck_ = new QCheckBox("Enabled");
    ctTypeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ConstraintType::SixDOF); ++i) {
        ctTypeCombo_->addItem(ConstraintTypeName(static_cast<ConstraintType>(i)));
    }
    ctTargetEdit_ = new QLineEdit();
    ctLimitMinSpin_ = MakeSpin(-360.0, 360.0, 1.0, 1);
    ctLimitMaxSpin_ = MakeSpin(-360.0, 360.0, 1.0, 1);
    auto ctAxisCb = [this]() { OnConstraintChanged(); };
    ctForm->addRow("Constraint", ctEnabledCheck_);
    ctForm->addRow("Type", ctTypeCombo_);
    ctForm->addRow("Target", ctTargetEdit_);
    ctForm->addRow("Axis", MakeVec3Row(ctAxisSpins_, -1.0, 1.0, 0.1, ctAxisCb));
    ctForm->addRow("Limit Min", ctLimitMinSpin_);
    ctForm->addRow("Limit Max", ctLimitMaxSpin_);
    detailLayout->addWidget(ctGroup);

    connect(ctEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnConstraintChanged);
    connect(ctTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnConstraintChanged);
    connect(ctTargetEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnConstraintChanged);
    connect(ctLimitMinSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnConstraintChanged);
    connect(ctLimitMaxSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnConstraintChanged);

    // Camera Component
    auto* camGroup = new QGroupBox("Camera");
    auto* camForm = new QFormLayout(camGroup);
    camEnabledCheck_ = new QCheckBox("Enabled");
    camMainCheck_ = new QCheckBox("Main Camera");
    camModeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(CameraMode::LookAt); ++i) {
        camModeCombo_->addItem(CameraModeName(static_cast<CameraMode>(i)));
    }
    camFovSpin_ = MakeSpin(20.0, 120.0, 1.0, 1);
    camTargetCombo_ = new QComboBox();
    camTargetCombo_->setEditable(true);
    if (camTargetCombo_->lineEdit()) {
        camTargetCombo_->lineEdit()->setPlaceholderText("(None — pick entity to lock)");
    }
    camSmoothSpin_ = MakeSpin(0.1, 30.0, 0.5, 1);
    auto camCb = [this]() { OnCameraComponentChanged(); };
    camForm->addRow("Camera", camEnabledCheck_);
    camForm->addRow("Active", camMainCheck_);
    camForm->addRow("Mode", camModeCombo_);
    camForm->addRow("FOV (deg)", camFovSpin_);
    camForm->addRow("Target", camTargetCombo_);
    camForm->addRow("Offset", MakeVec3Row(camOffsetSpins_, -100.0, 100.0, 0.2, camCb));
    camForm->addRow("Look At", MakeVec3Row(camLookOffsetSpins_, -100.0, 100.0, 0.2, camCb));
    camForm->addRow("Smooth", camSmoothSpin_);
    detailLayout->addWidget(camGroup);

    connect(camEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnCameraComponentChanged);
    connect(camMainCheck_, &QCheckBox::toggled, this, &MainWindow::OnCameraComponentChanged);
    connect(camModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnCameraComponentChanged);
    connect(camFovSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCameraComponentChanged);
    connect(camTargetCombo_, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::OnCameraComponentChanged);
    if (camTargetCombo_->lineEdit()) {
        connect(camTargetCombo_->lineEdit(), &QLineEdit::editingFinished, this, &MainWindow::OnCameraComponentChanged);
    }
    connect(camSmoothSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCameraComponentChanged);

    // Light Component (Directional / Point / Spot)
    auto* lightCompGroup = new QGroupBox("Light");
    auto* lcForm = new QFormLayout(lightCompGroup);
    lightEnabledCheck_ = new QCheckBox("Enabled");
    lightTypeCombo_ = new QComboBox();
    lightTypeCombo_->addItems({"Directional", "Point", "Spot"});
    lightColorBtn_ = new QPushButton();
    lightColorBtn_->setFixedHeight(22);
    lightIntensitySpin_ = MakeSpin(0.0, 50.0, 0.2, 2);
    lightRangeSpin_ = MakeSpin(0.5, 200.0, 0.5, 1);
    lightSpotAngleSpin_ = MakeSpin(5.0, 85.0, 1.0, 1);
    lightCastShadowsCheck_ = new QCheckBox("Cast Shadows");
    lcForm->addRow("Light", lightEnabledCheck_);
    lcForm->addRow("Type", lightTypeCombo_);
    lcForm->addRow("Color", lightColorBtn_);
    lcForm->addRow("Intensity", lightIntensitySpin_);
    lcForm->addRow("Range", lightRangeSpin_);
    lcForm->addRow("Spot Angle", lightSpotAngleSpin_);
    lcForm->addRow("Shadows", lightCastShadowsCheck_);
    detailLayout->addWidget(lightCompGroup);

    connect(lightEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightComponentChanged);
    connect(lightTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightColorBtn_, &QPushButton::clicked, this, &MainWindow::OnLightColorClicked);
    connect(lightIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightRangeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightSpotAngleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightCastShadowsCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightComponentChanged);

    // Audio (miniaudio)
    auto* audioGroup = new QGroupBox("Audio (miniaudio)");
    auto* audioForm = new QFormLayout(audioGroup);
    audioEnabledCheck_ = new QCheckBox("Enabled");
    auto* clipRow = new QWidget();
    auto* clipLayout = new QHBoxLayout(clipRow);
    clipLayout->setContentsMargins(0, 0, 0, 0);
    clipLayout->setSpacing(4);
    audioClipEdit_ = new QLineEdit();
    audioBrowseBtn_ = new QPushButton("Browse...");
    clipLayout->addWidget(audioClipEdit_, 1);
    clipLayout->addWidget(audioBrowseBtn_);

    audioVolumeSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    audioPitchSpin_ = MakeSpin(0.1, 4.0, 0.05, 2);
    audioLoopCheck_ = new QCheckBox("Loop");
    audioPlayOnStartCheck_ = new QCheckBox("Play on Start");
    audioSpatialCheck_ = new QCheckBox("3D Spatial");
    audioMinDistSpin_ = MakeSpin(0.05, 200.0, 0.5, 2);
    audioMaxDistSpin_ = MakeSpin(0.5, 500.0, 1.0, 2);

    auto* audioBtnRow = new QWidget();
    auto* audioBtnLayout = new QHBoxLayout(audioBtnRow);
    audioBtnLayout->setContentsMargins(0, 0, 0, 0);
    audioBtnLayout->setSpacing(4);
    audioPlayBtn_ = new QPushButton("Play Clip");
    audioStopBtn_ = new QPushButton("Stop");
    audioBtnLayout->addWidget(audioPlayBtn_);
    audioBtnLayout->addWidget(audioStopBtn_);

    auto* audioOptsWidget = new QWidget();
    auto* audioOptsLayout = new QVBoxLayout(audioOptsWidget);
    audioOptsLayout->setContentsMargins(0, 0, 0, 0);
    audioOptsLayout->setSpacing(2);
    audioOptsLayout->addWidget(audioLoopCheck_);
    audioOptsLayout->addWidget(audioPlayOnStartCheck_);
    audioOptsLayout->addWidget(audioSpatialCheck_);

    audioForm->addRow("Source", audioEnabledCheck_);
    audioForm->addRow("Clip", clipRow);
    audioForm->addRow("Volume", audioVolumeSpin_);
    audioForm->addRow("Pitch", audioPitchSpin_);
    audioForm->addRow("Options", audioOptsWidget);
    audioForm->addRow("Min Dist", audioMinDistSpin_);
    audioForm->addRow("Max Dist", audioMaxDistSpin_);
    audioForm->addRow(audioBtnRow);
    detailLayout->addWidget(audioGroup);

    connect(audioEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioClipEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnAudioChanged);
    connect(audioBrowseBtn_, &QPushButton::clicked, this, &MainWindow::OnBrowseAudioClip);
    connect(audioVolumeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioPitchSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioLoopCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioPlayOnStartCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioSpatialCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioMinDistSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioMaxDistSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioPlayBtn_, &QPushButton::clicked, this, &MainWindow::OnPlayEntityAudio);
    connect(audioStopBtn_, &QPushButton::clicked, this, &MainWindow::OnStopEntityAudio);

    // Script (Lua / Muss / Blueprint)
    auto* scriptGroup = new QGroupBox("Script (Lua / Muss / Blueprint)");
    auto* scriptForm = new QFormLayout(scriptGroup);
    scriptEnabledCheck_ = new QCheckBox("Enabled");
    auto* scriptRow = new QWidget();
    auto* scriptRowLayout = new QHBoxLayout(scriptRow);
    scriptRowLayout->setContentsMargins(0, 0, 0, 0);
    scriptRowLayout->setSpacing(4);
    scriptPathEdit_ = new QLineEdit();
    scriptBrowseBtn_ = new QPushButton("Browse...");
    scriptNewBtn_ = new QPushButton("New...");
    scriptEditBtn_ = new QPushButton("Edit");
    scriptRowLayout->addWidget(scriptPathEdit_, 1);
    scriptRowLayout->addWidget(scriptBrowseBtn_);
    scriptRowLayout->addWidget(scriptNewBtn_);
    scriptRowLayout->addWidget(scriptEditBtn_);

    scriptRunOnStartCheck_ = new QCheckBox("Run on Start");
    auto* scriptBtnRow = new QWidget();
    auto* scriptBtnLayout = new QHBoxLayout(scriptBtnRow);
    scriptBtnLayout->setContentsMargins(0, 0, 0, 0);
    scriptBtnLayout->setSpacing(4);
    scriptRunBtn_ = new QPushButton("Run");
    scriptCheckBtn_ = new QPushButton("Check");
    scriptEmitIrBtn_ = new QPushButton("Emit IR");
    scriptBtnLayout->addWidget(scriptRunBtn_);
    scriptBtnLayout->addWidget(scriptCheckBtn_);
    scriptBtnLayout->addWidget(scriptEmitIrBtn_);

    scriptForm->addRow("Script", scriptEnabledCheck_);
    scriptForm->addRow("File", scriptRow);
    scriptForm->addRow("Start", scriptRunOnStartCheck_);
    scriptForm->addRow(scriptBtnRow);
    detailLayout->addWidget(scriptGroup);

    connect(scriptEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnScriptChanged);
    connect(scriptPathEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnScriptChanged);
    connect(scriptBrowseBtn_, &QPushButton::clicked, this, &MainWindow::OnBrowseScript);
    connect(scriptNewBtn_, &QPushButton::clicked, this, [this]() {
        QMenu m(this);
        connect(m.addAction("New Blueprint (.piblueprint)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Blueprint); });
        connect(m.addAction("New Lua Script (.lua)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Lua); });
        connect(m.addAction("New Muss Script (.muss)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Muss); });
        m.exec(QCursor::pos());
    });
    connect(scriptEditBtn_, &QPushButton::clicked, this, &MainWindow::OnEditEntityScript);
    connect(scriptRunOnStartCheck_, &QCheckBox::toggled, this, &MainWindow::OnScriptChanged);
    connect(scriptRunBtn_, &QPushButton::clicked, this, &MainWindow::OnRunEntityScript);
    connect(scriptCheckBtn_, &QPushButton::clicked, this, &MainWindow::OnCheckEntityScript);
    connect(scriptEmitIrBtn_, &QPushButton::clicked, this, &MainWindow::OnEmitMussIr);

    // Parci Particle Engine
    auto* parciGroup = new QGroupBox("Parci Particle Engine");
    auto* parciForm = new QFormLayout(parciGroup);
    parciEnabledCheck_ = new QCheckBox("Enabled");
    parciEditPreviewCheck_ = new QCheckBox("Preview in Edit Mode");
    parciPresetCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ParciPreset::Custom); ++i) {
        parciPresetCombo_->addItem(ParciPresetName(static_cast<ParciPreset>(i)));
    }
    parciEmitShapeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ParciEmitShape::Ring); ++i) {
        parciEmitShapeCombo_->addItem(ParciEmitShapeName(static_cast<ParciEmitShape>(i)));
    }
    parciParticleShapeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ParciParticleShape::StarFlare); ++i) {
        parciParticleShapeCombo_->addItem(ParciParticleShapeName(static_cast<ParciParticleShape>(i)));
    }
    parciRateSpin_ = MakeSpin(0.0, 2000.0, 5.0, 1);
    parciRadiusSpin_ = MakeSpin(0.0, 50.0, 0.05, 2);
    parciSpeedMinSpin_ = MakeSpin(0.0, 80.0, 0.2, 2);
    parciSpeedMaxSpin_ = MakeSpin(0.0, 80.0, 0.2, 2);
    parciSizeStartSpin_ = MakeSpin(0.01, 20.0, 0.05, 2);
    parciSizeEndSpin_ = MakeSpin(0.01, 20.0, 0.05, 2);
    parciGravitySpin_ = MakeSpin(-40.0, 40.0, 0.25, 2);
    parciTurbulenceSpin_ = MakeSpin(0.0, 20.0, 0.1, 2);
    parciBounceSpin_ = MakeSpin(0.0, 0.98, 0.05, 2);
    parciStretchSpin_ = MakeSpin(0.0, 1.0, 0.01, 3);
    parciAdditiveCheck_ = new QCheckBox("Additive (HDR Glow)");
    parciStartColorBtn_ = new QPushButton("Start Color");
    parciEndColorBtn_ = new QPushButton("End Color");
    parciBurstBtn_ = new QPushButton("Burst Now");

    auto* parciColorRow = new QWidget();
    auto* parciColorLayout = new QHBoxLayout(parciColorRow);
    parciColorLayout->setContentsMargins(0, 0, 0, 0);
    parciColorLayout->setSpacing(4);
    parciColorLayout->addWidget(parciStartColorBtn_);
    parciColorLayout->addWidget(parciEndColorBtn_);

    auto* parciPresetRow = new QWidget();
    auto* parciPresetLayout = new QHBoxLayout(parciPresetRow);
    parciPresetLayout->setContentsMargins(0, 0, 0, 0);
    parciPresetLayout->setSpacing(4);
    parciPresetLayout->addWidget(parciPresetCombo_, 1);
    parciPresetLayout->addWidget(parciBurstBtn_);

    parciForm->addRow("Parci", parciEnabledCheck_);
    parciForm->addRow("", parciEditPreviewCheck_);
    parciForm->addRow("Preset", parciPresetRow);
    parciForm->addRow("Emit Shape", parciEmitShapeCombo_);
    parciForm->addRow("Particle", parciParticleShapeCombo_);
    parciForm->addRow("Rate (/s)", parciRateSpin_);
    parciForm->addRow("Radius", parciRadiusSpin_);
    parciForm->addRow("Speed Min", parciSpeedMinSpin_);
    parciForm->addRow("Speed Max", parciSpeedMaxSpin_);
    parciForm->addRow("Size Start", parciSizeStartSpin_);
    parciForm->addRow("Size End", parciSizeEndSpin_);
    parciForm->addRow("Gravity", parciGravitySpin_);
    parciForm->addRow("Turbulence", parciTurbulenceSpin_);
    parciForm->addRow("Bounce", parciBounceSpin_);
    parciForm->addRow("Stretch", parciStretchSpin_);
    parciForm->addRow("Blend", parciAdditiveCheck_);
    parciForm->addRow("Colors", parciColorRow);
    detailLayout->addWidget(parciGroup);

    connect(parciEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnParciChanged);
    connect(parciEditPreviewCheck_, &QCheckBox::toggled, this, &MainWindow::OnParciChanged);
    connect(parciPresetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnParciPresetChanged);
    connect(parciEmitShapeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnParciChanged);
    connect(parciParticleShapeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnParciChanged);
    connect(parciRateSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSpeedMinSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSpeedMaxSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSizeStartSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSizeEndSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciGravitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciTurbulenceSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciBounceSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciStretchSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciAdditiveCheck_, &QCheckBox::toggled, this, &MainWindow::OnParciChanged);
    connect(parciBurstBtn_, &QPushButton::clicked, this, &MainWindow::OnParciBurstClicked);
    connect(parciStartColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const auto& c = e->parci.colorStart;
        const QColor init(qBound(0, int(c[0] * 80.0f), 255), qBound(0, int(c[1] * 80.0f), 255), qBound(0, int(c[2] * 80.0f), 255));
        const QColor chosen = QColorDialog::getColor(init, this, "Parci Start Color");
        if (chosen.isValid()) {
            const float hdrGain = e->parci.additive ? 3.2f : 1.0f;
            e->parci.colorStart = {chosen.redF() * hdrGain, chosen.greenF() * hdrGain, chosen.blueF() * hdrGain, c[3]};
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    });
    connect(parciEndColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const auto& c = e->parci.colorEnd;
        const QColor init(qBound(0, int(c[0] * 255.0f), 255), qBound(0, int(c[1] * 255.0f), 255), qBound(0, int(c[2] * 255.0f), 255));
        const QColor chosen = QColorDialog::getColor(init, this, "Parci End Color");
        if (chosen.isValid()) {
            e->parci.colorEnd = {chosen.redF(), chosen.greenF(), chosen.blueF(), c[3]};
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    });

    // Animation (.pianim)
    auto* animGroup = new QGroupBox("Animation (.pianim)");
    auto* animForm = new QFormLayout(animGroup);
    animEnabledCheck_ = new QCheckBox("Enabled");
    auto* animPathRow = new QWidget();
    auto* animPathLayout = new QHBoxLayout(animPathRow);
    animPathLayout->setContentsMargins(0, 0, 0, 0);
    animPathLayout->setSpacing(4);
    animClipPathEdit_ = new QLineEdit();
    animBrowseBtn_ = new QPushButton("...");
    animBrowseBtn_->setFixedWidth(28);
    animOpenTimelineBtn_ = new QPushButton("Timeline");
    animPathLayout->addWidget(animClipPathEdit_, 1);
    animPathLayout->addWidget(animBrowseBtn_);
    animPathLayout->addWidget(animOpenTimelineBtn_);
    animPlayOnStartCheck_ = new QCheckBox("Play on Start");
    animLoopCheck_ = new QCheckBox("Loop");
    animSpeedSpin_ = MakeSpin(0.0, 16.0, 0.1, 2);
    animForm->addRow("State", animEnabledCheck_);
    animForm->addRow("Clip", animPathRow);
    animForm->addRow("Startup", animPlayOnStartCheck_);
    animForm->addRow("Playback", animLoopCheck_);
    animForm->addRow("Speed", animSpeedSpin_);
    detailLayout->addWidget(animGroup);

    auto applyAnim = [this]() {
        if (updatingUi_) return;
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            e->animation.enabled = animEnabledCheck_->isChecked();
            e->animation.clipPath = animClipPathEdit_->text().trimmed().toStdString();
            e->animation.playOnStart = animPlayOnStartCheck_->isChecked();
            e->animation.loop = animLoopCheck_->isChecked();
            e->animation.speed = static_cast<float>(animSpeedSpin_->value());
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    };
    connect(animEnabledCheck_, &QCheckBox::toggled, this, applyAnim);
    connect(animClipPathEdit_, &QLineEdit::editingFinished, this, applyAnim);
    connect(animPlayOnStartCheck_, &QCheckBox::toggled, this, applyAnim);
    connect(animLoopCheck_, &QCheckBox::toggled, this, applyAnim);
    connect(animSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyAnim);
    connect(animBrowseBtn_, &QPushButton::clicked, this, [this]() {
        const QString startDir = currentProjectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(currentProjectDir_)).filePath("Animations");
        const QString path = QFileDialog::getOpenFileName(this, "Choose Animation Clip", startDir, "Pi Animation (*.pianim)");
        if (!path.isEmpty()) {
            animClipPathEdit_->setText(QDir::cleanPath(path));
            animEnabledCheck_->setChecked(true);
            if (timelineWidget_) timelineWidget_->LoadClipFile(QDir::cleanPath(path).toStdString());
        }
    });
    connect(animOpenTimelineBtn_, &QPushButton::clicked, this, [this]() {
        if (timelineDock_) { timelineDock_->show(); timelineDock_->raise(); }
        if (timelineWidget_) {
            timelineWidget_->SetSceneContext(&scene_, selectedEntityId_);
            const std::string p = animClipPathEdit_->text().trimmed().toStdString();
            if (!p.empty()) timelineWidget_->LoadClipFile(p);
        }
    });

    // Spline Path (Catmull-Rom)
    auto* splineGroup = new QGroupBox("Spline Path");
    auto* splineForm = new QFormLayout(splineGroup);
    splineEnabledCheck_ = new QCheckBox("Enabled");
    splineClosedCheck_ = new QCheckBox("Closed Loop");
    splineFollowCheck_ = new QCheckBox("Follow in Play");
    splineOrientCheck_ = new QCheckBox("Orient to Path");
    splinePingPongCheck_ = new QCheckBox("Ping-Pong");
    splineSpeedSpin_ = MakeSpin(0.0, 100.0, 0.5, 2);
    splinePointsLabel_ = new QLabel("0 points");
    auto* spBtns = new QHBoxLayout();
    auto* spAddPtBtn = new QPushButton("+ Point");
    auto* spLoopBtn = new QPushButton("Sample Loop");
    auto* spClearBtn = new QPushButton("Clear");
    spBtns->addWidget(spAddPtBtn);
    spBtns->addWidget(spLoopBtn);
    spBtns->addWidget(spClearBtn);
    splineForm->addRow("State", splineEnabledCheck_);
    splineForm->addRow("Loop", splineClosedCheck_);
    splineForm->addRow("Follow", splineFollowCheck_);
    splineForm->addRow("Orient", splineOrientCheck_);
    splineForm->addRow("Bounce", splinePingPongCheck_);
    splineForm->addRow("Speed", splineSpeedSpin_);
    splineForm->addRow("Control Pts", splinePointsLabel_);
    splineForm->addRow(spBtns);
    detailLayout->addWidget(splineGroup);

    // Engine-native Game UI Canvas (Scene v16)
    auto* uiGroup = new QGroupBox("UI Canvas (HUD)");
    auto* uiForm = new QFormLayout(uiGroup);
    uiEnabledCheck_ = new QCheckBox("Enabled");
    uiTypeCombo_ = new QComboBox();
    uiTypeCombo_->addItem("Panel", static_cast<int>(UiElementType::Panel));
    uiTypeCombo_->addItem("Label", static_cast<int>(UiElementType::Label));
    uiTypeCombo_->addItem("Progress Bar", static_cast<int>(UiElementType::ProgressBar));
    uiTypeCombo_->addItem("Crosshair", static_cast<int>(UiElementType::Crosshair));
    uiXSpin_ = MakeSpin(0.0, 1.0, 0.01, 3);
    uiYSpin_ = MakeSpin(0.0, 1.0, 0.01, 3);
    uiWSpin_ = MakeSpin(0.001, 1.0, 0.01, 3);
    uiHSpin_ = MakeSpin(0.001, 1.0, 0.005, 3);
    uiTextEdit_ = new QLineEdit();
    uiValueSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    uiFontScaleSpin_ = MakeSpin(0.25, 6.0, 0.1, 2);
    uiShowInEditCheck_ = new QCheckBox("Show in Edit Viewport");
    uiBgColorBtn_ = new QPushButton("BG Color");
    uiAccentColorBtn_ = new QPushButton("Accent Color");
    auto* uiPosRow = new QHBoxLayout();
    uiPosRow->addWidget(uiXSpin_); uiPosRow->addWidget(uiYSpin_);
    auto* uiSizeRow = new QHBoxLayout();
    uiSizeRow->addWidget(uiWSpin_); uiSizeRow->addWidget(uiHSpin_);
    auto* uiColRow = new QHBoxLayout();
    uiColRow->addWidget(uiBgColorBtn_); uiColRow->addWidget(uiAccentColorBtn_);
    uiForm->addRow("State", uiEnabledCheck_);
    uiForm->addRow("Type", uiTypeCombo_);
    uiForm->addRow("Pos (X, Y)", uiPosRow);
    uiForm->addRow("Size (W, H)", uiSizeRow);
    uiForm->addRow("Text", uiTextEdit_);
    uiForm->addRow("Value", uiValueSpin_);
    uiForm->addRow("Font Scale", uiFontScaleSpin_);
    uiForm->addRow("", uiShowInEditCheck_);
    uiForm->addRow("Colors", uiColRow);
    detailLayout->addWidget(uiGroup);

    connect(uiEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnUiElementChanged);
    connect(uiTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiXSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiYSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiWSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiHSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiTextEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnUiElementChanged);
    connect(uiValueSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiFontScaleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiShowInEditCheck_, &QCheckBox::toggled, this, &MainWindow::OnUiElementChanged);
    connect(uiBgColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const QColor cur = QColor::fromRgbF(e->ui.color[0], e->ui.color[1], e->ui.color[2], e->ui.color[3]);
        const QColor picked = QColorDialog::getColor(cur, this, "UI Background Color", QColorDialog::ShowAlphaChannel);
        if (picked.isValid()) {
            e->ui.color = {static_cast<float>(picked.redF()), static_cast<float>(picked.greenF()), static_cast<float>(picked.blueF()), static_cast<float>(picked.alphaF())};
            MarkDirty(true);
            RefreshInspector();
        }
    });
    connect(uiAccentColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const QColor cur = QColor::fromRgbF(e->ui.accentColor[0], e->ui.accentColor[1], e->ui.accentColor[2], e->ui.accentColor[3]);
        const QColor picked = QColorDialog::getColor(cur, this, "UI Accent Color", QColorDialog::ShowAlphaChannel);
        if (picked.isValid()) {
            e->ui.accentColor = {static_cast<float>(picked.redF()), static_cast<float>(picked.greenF()), static_cast<float>(picked.blueF()), static_cast<float>(picked.alphaF())};
            MarkDirty(true);
            RefreshInspector();
        }
    });

    auto* aiGroup = new QGroupBox("AI & Perception");
    auto* aiForm = new QFormLayout(aiGroup);
    aiEnabledCheck_ = new QCheckBox("Enable AI Agent");
    aiBehaviorCombo_ = new QComboBox();
    aiBehaviorCombo_->addItems({"Idle", "Patrol", "Chase Perceived", "Behavior Tree"});
    aiSightRangeSpin_ = new QDoubleSpinBox(); aiSightRangeSpin_->setRange(0.5, 200.0); aiSightRangeSpin_->setDecimals(1);
    aiSightAngleSpin_ = new QDoubleSpinBox(); aiSightAngleSpin_->setRange(5.0, 180.0); aiSightAngleSpin_->setDecimals(1);
    aiHearingRangeSpin_ = new QDoubleSpinBox(); aiHearingRangeSpin_->setRange(0.0, 200.0); aiHearingRangeSpin_->setDecimals(1);
    aiMoveSpeedSpin_ = new QDoubleSpinBox(); aiMoveSpeedSpin_->setRange(0.0, 50.0); aiMoveSpeedSpin_->setDecimals(1);
    aiStimulusCheck_ = new QCheckBox("Stimulus Source (Perceivable)");
    aiPatrolTargetEdit_ = new QLineEdit(); aiPatrolTargetEdit_->setPlaceholderText("Waypoint entity name");
    aiTeamSpin_ = new QSpinBox(); aiTeamSpin_->setRange(0, 16);
    aiForm->addRow("", aiEnabledCheck_);
    aiForm->addRow("Behavior", aiBehaviorCombo_);
    aiForm->addRow("Sight Range (m)", aiSightRangeSpin_);
    aiForm->addRow("Sight Half-Angle", aiSightAngleSpin_);
    aiForm->addRow("Hearing Range (m)", aiHearingRangeSpin_);
    aiForm->addRow("Move Speed", aiMoveSpeedSpin_);
    aiForm->addRow("", aiStimulusCheck_);
    aiForm->addRow("Patrol Target", aiPatrolTargetEdit_);
    aiForm->addRow("Team ID", aiTeamSpin_);
    detailLayout->addWidget(aiGroup);

    connect(aiEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnAiComponentChanged);
    connect(aiBehaviorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiSightRangeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiSightAngleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiHearingRangeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiMoveSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiStimulusCheck_, &QCheckBox::toggled, this, &MainWindow::OnAiComponentChanged);
    connect(aiPatrolTargetEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnAiComponentChanged);
    connect(aiTeamSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);

    auto* spGroup = new QGroupBox("Paper 2D Sprite");
    auto* spForm = new QFormLayout(spGroup);
    spEnabledCheck_ = new QCheckBox("Enable 2D Sprite");
    spTexEdit_ = new QLineEdit(); spTexEdit_->setPlaceholderText("PNG texture / flipbook sheet");
    auto* spTexBrowse = new QPushButton("PNG...");
    auto* spTexRow = new QHBoxLayout(); spTexRow->addWidget(spTexEdit_, 1); spTexRow->addWidget(spTexBrowse);
    spColsSpin_ = new QSpinBox(); spColsSpin_->setRange(1, 64); spColsSpin_->setValue(1);
    spRowsSpin_ = new QSpinBox(); spRowsSpin_->setRange(1, 64); spRowsSpin_->setValue(1);
    spFpsSpin_ = new QDoubleSpinBox(); spFpsSpin_->setRange(0.0, 120.0); spFpsSpin_->setValue(8.0);
    spFrameSpin_ = new QSpinBox(); spFrameSpin_->setRange(0, 4096); spFrameSpin_->setValue(0);
    spWidthSpin_ = new QDoubleSpinBox(); spWidthSpin_->setRange(0.05, 100.0); spWidthSpin_->setValue(2.0);
    spHeightSpin_ = new QDoubleSpinBox(); spHeightSpin_->setRange(0.05, 100.0); spHeightSpin_->setValue(2.0);
    spBillboardCheck_ = new QCheckBox("Billboard (Face Camera)"); spBillboardCheck_->setChecked(true);
    spPlayingCheck_ = new QCheckBox("Play Flipbook"); spPlayingCheck_->setChecked(true);
    spForm->addRow("", spEnabledCheck_);
    spForm->addRow("Texture", spTexRow);
    spForm->addRow("Cols", spColsSpin_);
    spForm->addRow("Rows", spRowsSpin_);
    spForm->addRow("FPS", spFpsSpin_);
    spForm->addRow("Frame", spFrameSpin_);
    spForm->addRow("Width", spWidthSpin_);
    spForm->addRow("Height", spHeightSpin_);
    spForm->addRow("", spBillboardCheck_);
    spForm->addRow("", spPlayingCheck_);
    detailLayout->addWidget(spGroup);

    connect(spEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnSpriteComponentChanged);
    connect(spTexEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnSpriteComponentChanged);
    connect(spTexBrowse, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, "Select Sprite PNG", QString(), "PNG Images (*.png);;All Files (*.*)");
        if (!p.isEmpty()) { spTexEdit_->setText(p); OnSpriteComponentChanged(); }
    });
    connect(spColsSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spRowsSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spFpsSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spFrameSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spWidthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spHeightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spBillboardCheck_, &QCheckBox::toggled, this, &MainWindow::OnSpriteComponentChanged);
    connect(spPlayingCheck_, &QCheckBox::toggled, this, &MainWindow::OnSpriteComponentChanged);

    auto applySpline = [this]() {
        if (updatingUi_) return;
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            e->spline.enabled = splineEnabledCheck_->isChecked();
            e->spline.closedLoop = splineClosedCheck_->isChecked();
            e->spline.followInPlay = splineFollowCheck_->isChecked();
            e->spline.orientToPath = splineOrientCheck_->isChecked();
            e->spline.pingPong = splinePingPongCheck_->isChecked();
            e->spline.speed = static_cast<float>(splineSpeedSpin_->value());
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    };
    connect(splineEnabledCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineClosedCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineFollowCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineOrientCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splinePingPongCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applySpline);
    connect(spAddPtBtn, &QPushButton::clicked, this, [this]() {
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot("Add Spline Point");
            e->spline.enabled = true;
            e->spline.points.push_back(e->transform.position);
            MarkDirty(true);
            RefreshInspector();
        }
    });
    connect(spLoopBtn, &QPushButton::clicked, this, [this]() {
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot("Create Sample Spline Loop");
            const auto p = e->transform.position;
            e->spline.enabled = true;
            e->spline.closedLoop = true;
            e->spline.followInPlay = true;
            e->spline.orientToPath = true;
            e->spline.points = {
                {p[0] - 8.0f, p[1], p[2] - 8.0f},
                {p[0] + 8.0f, p[1] + 2.0f, p[2] - 8.0f},
                {p[0] + 8.0f, p[1], p[2] + 8.0f},
                {p[0] - 8.0f, p[1] + 2.0f, p[2] + 8.0f}
            };
            MarkDirty(true);
            RefreshInspector();
        }
    });
    connect(spClearBtn, &QPushButton::clicked, this, [this]() {
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot("Clear Spline Points");
            e->spline.points.clear();
            MarkDirty(true);
            RefreshInspector();
        }
    });

    detailLayout->addStretch(1);

    entityInspectorStack_->addWidget(detailPage);
    entityScroll->setWidget(entityInspectorStack_);
    tabs->addTab(entityScroll, "Entity");

    // --- Tab 2: Lighting ---
    auto* lightScroll = new QScrollArea();
    lightScroll->setWidgetResizable(true);
    auto* lightPage = new QWidget();
    auto* lightLayout = new QVBoxLayout(lightPage);
    lightLayout->setContentsMargins(8, 8, 8, 8);
    lightLayout->setSpacing(8);

    auto* presetGroup = new QGroupBox("Atmosphere Presets");
    auto* presetRow = new QHBoxLayout(presetGroup);
    atmospherePresetCombo_ = new QComboBox();
    atmospherePresetCombo_->addItems({"Midday Clear", "Golden Hour", "Sunset", "Blue Hour", "Night Moonlit", "Overcast", "Storm"});
    auto* applyPresetBtn = new QPushButton("Apply");
    presetRow->addWidget(atmospherePresetCombo_, 1);
    presetRow->addWidget(applyPresetBtn);
    lightLayout->addWidget(presetGroup);
    connect(applyPresetBtn, &QPushButton::clicked, this, [this]() {
        ApplyAtmospherePreset(atmospherePresetCombo_->currentIndex());
    });

    auto* todGroup = new QGroupBox("Time of Day & Day/Night Cycle");
    auto* todForm = new QFormLayout(todGroup);
    timeOfDaySpin_ = MakeSpin(0.0, 24.0, 0.25, 2);
    timeOfDaySpin_->setSuffix(" h");
    dayCycleCheck_ = new QCheckBox("Enable Dynamic Cycle in Play Mode");
    dayCycleSpeedSpin_ = MakeSpin(0.0, 12.0, 0.05, 2);
    dayCycleSpeedSpin_->setSuffix(" h/s");
    todForm->addRow("Hour", timeOfDaySpin_);
    todForm->addRow("Cycle", dayCycleCheck_);
    todForm->addRow("Speed", dayCycleSpeedSpin_);
    lightLayout->addWidget(todGroup);
    connect(timeOfDaySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (updatingUi_) return;
        scene_.Lighting().timeOfDayHours = static_cast<float>(v);
        TimeOfDay::ApplyToLighting(scene_.Lighting(), &scene_);
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RefreshLightingControls();
    });
    connect(dayCycleCheck_, &QCheckBox::toggled, this, [this](bool on) {
        if (updatingUi_) return;
        scene_.Lighting().dayCycleEnabled = on;
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(dayCycleSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (updatingUi_) return;
        scene_.Lighting().dayCycleSpeed = static_cast<float>(v);
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });

    auto* sunGroup = new QGroupBox("Directional Sun & Environment");
    auto* lightForm = new QFormLayout(sunGroup);

    sunAzimuthSpin_ = MakeSpin(-360.0, 360.0, 2.0, 1);
    sunElevationSpin_ = MakeSpin(5.0, 89.0, 2.0, 1);
    sunColorBtn_ = new QPushButton();
    sunColorBtn_->setFixedHeight(24);
    sunIntensitySpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    ambientIntensitySpin_ = MakeSpin(0.0, 3.0, 0.05, 2);
    bgColorBtn_ = new QPushButton();
    bgColorBtn_->setFixedHeight(24);

    lightForm->addRow("Azimuth (deg)", sunAzimuthSpin_);
    lightForm->addRow("Elevation (deg)", sunElevationSpin_);
    lightForm->addRow("Sun Color", sunColorBtn_);
    lightForm->addRow("Sun Intensity", sunIntensitySpin_);
    lightForm->addRow("Ambient", ambientIntensitySpin_);
    lightForm->addRow("Background", bgColorBtn_);
    lightLayout->addWidget(sunGroup);

    auto* postGroup = new QGroupBox("Shadows, Bloom & Tone Mapping");
    auto* postForm = new QFormLayout(postGroup);
    shadowsEnabledCheck_ = new QCheckBox("Soft Shadows (PCF)");
    shadowStrengthSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    bloomEnabledCheck_ = new QCheckBox("Emissive Bloom");
    bloomThresholdSpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    bloomIntensitySpin_ = MakeSpin(0.0, 3.0, 0.05, 2);
    planarReflGlobalCheck_ = new QCheckBox("Planar Reflections");
    acesEnabledCheck_ = new QCheckBox("ACES Filmic");
    exposureSpin_ = MakeSpin(0.1, 5.0, 0.05, 2);

    postForm->addRow("Shadows", shadowsEnabledCheck_);
    postForm->addRow("Shadow Str", shadowStrengthSpin_);
    postForm->addRow("Bloom", bloomEnabledCheck_);
    postForm->addRow("Bloom Thr", bloomThresholdSpin_);
    postForm->addRow("Bloom Int", bloomIntensitySpin_);
    postForm->addRow("Reflections", planarReflGlobalCheck_);
    postForm->addRow("Tone Map", acesEnabledCheck_);
    postForm->addRow("Exposure", exposureSpin_);
    lightLayout->addWidget(postGroup);

    auto* skyGroup = new QGroupBox("Atmosphere & Volumetric Clouds");
    auto* skyForm = new QFormLayout(skyGroup);
    skyEnabledCheck_ = new QCheckBox("Physical Sky (Rayleigh + Mie)");
    cloudsEnabledCheck_ = new QCheckBox("Procedural 3D Clouds");
    cloudCoverageSpin_ = MakeSpin(0.0, 1.0, 0.02, 2);
    cloudDensitySpin_ = MakeSpin(0.05, 2.5, 0.05, 2);
    cloudAltitudeSpin_ = MakeSpin(400.0, 5000.0, 100.0, 0);
    cloudWindSpin_ = MakeSpin(0.0, 80.0, 1.0, 1);
    skyForm->addRow("Sky", skyEnabledCheck_);
    skyForm->addRow("Clouds", cloudsEnabledCheck_);
    skyForm->addRow("Coverage", cloudCoverageSpin_);
    skyForm->addRow("Density", cloudDensitySpin_);
    skyForm->addRow("Altitude (m)", cloudAltitudeSpin_);
    skyForm->addRow("Wind (m/s)", cloudWindSpin_);
    lightLayout->addWidget(skyGroup);

    auto* gradeGroup = new QGroupBox("Color Grading, SSAO & Sun Shafts");
    auto* gradeForm = new QFormLayout(gradeGroup);
    ssaoEnabledCheck_ = new QCheckBox("Enabled");
    ssaoIntensitySpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    ssaoRadiusSpin_ = MakeSpin(0.15, 4.0, 0.05, 2);
    colorSaturationSpin_ = MakeSpin(0.0, 2.5, 0.05, 2);
    colorContrastSpin_ = MakeSpin(0.25, 2.5, 0.05, 2);
    colorTempSpin_ = MakeSpin(-1.0, 1.0, 0.05, 2);
    vignetteSpin_ = MakeSpin(0.0, 1.0, 0.02, 2);
    sunShaftSpin_ = MakeSpin(0.0, 2.0, 0.02, 2);
    gradeForm->addRow("SSAO", ssaoEnabledCheck_);
    gradeForm->addRow("SSAO Int", ssaoIntensitySpin_);
    gradeForm->addRow("SSAO Radius", ssaoRadiusSpin_);
    gradeForm->addRow("Saturation", colorSaturationSpin_);
    gradeForm->addRow("Contrast", colorContrastSpin_);
    gradeForm->addRow("Temperature", colorTempSpin_);
    gradeForm->addRow("Vignette", vignetteSpin_);
    gradeForm->addRow("Sun Shafts", sunShaftSpin_);
    lightLayout->addWidget(gradeGroup);
    lightLayout->addStretch(1);

    connect(ssaoEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(ssaoIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(ssaoRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(colorSaturationSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(colorContrastSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(colorTempSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(vignetteSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunShaftSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);

    connect(skyEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(cloudsEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(cloudCoverageSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(cloudDensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(cloudAltitudeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(cloudWindSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);

    connect(shadowsEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(shadowStrengthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(bloomEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(bloomThresholdSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(bloomIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(planarReflGlobalCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(acesEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(exposureSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);

    connect(sunAzimuthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunElevationSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(ambientIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunColorBtn_, &QPushButton::clicked, this, &MainWindow::OnSunColorClicked);
    connect(bgColorBtn_, &QPushButton::clicked, this, &MainWindow::OnBackgroundColorClicked);

    lightScroll->setWidget(lightPage);
    tabs->addTab(lightScroll, "Lighting");

    // --- Tab 3: World (NVIDIA PhysX 5 + miniaudio) ---
    auto* worldPage = new QWidget();
    auto* worldLayout = new QVBoxLayout(worldPage);
    worldLayout->setContentsMargins(8, 8, 8, 8);
    worldLayout->setSpacing(8);

    auto* worldPhysGroup = new QGroupBox("Physics (NVIDIA PhysX 5)");
    auto* worldPhysForm = new QFormLayout(worldPhysGroup);
    worldSimStateLabel_ = new QLabel("Edit");
    worldBodiesLabel_ = new QLabel("0");
    worldPhysXExtraLabel_ = new QLabel("0 veh | 0 char | 0 sb | 0 ct | 0 rag");
    worldPhysXExtraLabel_->setWordWrap(true);
    spawnRagdollBtn_ = new QPushButton("Spawn Ragdoll");
    auto gravityCb = [this]() { OnGravityChanged(); };
    worldPhysForm->addRow("State", worldSimStateLabel_);
    worldPhysForm->addRow("Bodies", worldBodiesLabel_);
    worldPhysForm->addRow("Modules", worldPhysXExtraLabel_);
    worldPhysForm->addRow("Gravity", MakeVec3Row(gravitySpins_, -100.0, 100.0, 0.5, gravityCb));
    worldPhysForm->addRow(spawnRagdollBtn_);
    worldLayout->addWidget(worldPhysGroup);
    connect(spawnRagdollBtn_, &QPushButton::clicked, this, &MainWindow::OnSpawnRagdoll);

    auto* worldInputGroup = new QGroupBox("Input (SDL3)");
    auto* worldInputForm = new QFormLayout(worldInputGroup);
    inputStatusLabel_ = new QLabel();
    inputGamepadLabel_ = new QLabel("None");
    inputGamepadLabel_->setWordWrap(true);
    worldInputForm->addRow("Backend", inputStatusLabel_);
    worldInputForm->addRow("Gamepad", inputGamepadLabel_);
    worldLayout->addWidget(worldInputGroup);

    auto* worldAudioGroup = new QGroupBox("Audio (miniaudio 0.11)");
    auto* worldAudioForm = new QFormLayout(worldAudioGroup);
    audioDeviceLabel_ = new QLabel();
    audioDeviceLabel_->setWordWrap(true);
    audioFormatLabel_ = new QLabel();

    auto* masterRow = new QWidget();
    auto* masterLayout = new QHBoxLayout(masterRow);
    masterLayout->setContentsMargins(0, 0, 0, 0);
    masterLayout->setSpacing(6);
    masterVolumeSlider_ = new QSlider(Qt::Horizontal);
    masterVolumeSlider_->setRange(0, 200);
    masterVolumeSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    masterVolumeSpin_->setFixedWidth(56);
    masterLayout->addWidget(masterVolumeSlider_, 1);
    masterLayout->addWidget(masterVolumeSpin_);

    auto* worldAudioBtns = new QWidget();
    auto* worldAudioBtnsLayout = new QHBoxLayout(worldAudioBtns);
    worldAudioBtnsLayout->setContentsMargins(0, 0, 0, 0);
    worldAudioBtnsLayout->setSpacing(4);
    testToneBtn_ = new QPushButton("Test Tone (440 Hz)");
    stopAllAudioBtn_ = new QPushButton("Stop All");
    worldAudioBtnsLayout->addWidget(testToneBtn_);
    worldAudioBtnsLayout->addWidget(stopAllAudioBtn_);

    worldAudioForm->addRow("Device", audioDeviceLabel_);
    worldAudioForm->addRow("Format", audioFormatLabel_);
    worldAudioForm->addRow("Master Vol", masterRow);
    worldAudioForm->addRow(worldAudioBtns);
    worldLayout->addWidget(worldAudioGroup);

    auto* worldScriptGroup = new QGroupBox("Scripting (Muss & Lua)");
    auto* worldScriptForm = new QFormLayout(worldScriptGroup);
    mussStatusLabel_ = new QLabel();
    mussStatusLabel_->setWordWrap(true);
    luaStatusLabel_ = new QLabel();
    worldScriptForm->addRow("Muss", mussStatusLabel_);
    worldScriptForm->addRow("Lua", luaStatusLabel_);
    worldLayout->addWidget(worldScriptGroup);

    worldLayout->addStretch(1);

    connect(masterVolumeSlider_, &QSlider::valueChanged, this, &MainWindow::OnMasterVolumeSliderChanged);
    connect(masterVolumeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMasterVolumeSpinChanged);
    connect(testToneBtn_, &QPushButton::clicked, this, &MainWindow::OnPlayTestTone);
    connect(stopAllAudioBtn_, &QPushButton::clicked, this, &MainWindow::OnStopAllAudio);

    tabs->addTab(worldPage, "World");

    inspectorDock_->setWidget(tabs);
    addDockWidget(Qt::RightDockWidgetArea, inspectorDock_);
    if (hierarchyDock_) {
        splitDockWidget(hierarchyDock_, inspectorDock_, Qt::Vertical);
    }
}


} // namespace Pi
