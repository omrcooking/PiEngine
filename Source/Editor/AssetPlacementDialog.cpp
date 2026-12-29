#include "Editor/AssetPlacementDialog.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace Pi {

AssetPlacementDialog::AssetPlacementDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle("Asset Placement Brush");
    setMinimumWidth(360);
    setWindowFlag(Qt::Tool, true);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    activeCheck_ = new QCheckBox("Placement Mode Active (Left-Click on Terrain/Ground)");
    activeCheck_->setStyleSheet("QCheckBox { font-weight: 600; color: #e2e8f0; }");
    layout->addWidget(activeCheck_);

    auto* form = new QFormLayout();
    form->setSpacing(8);

    kindCombo_ = new QComboBox();
    kindCombo_->addItem("Pine Tree (Procedural)", static_cast<int>(PlacementAssetKind::PineTree));
    kindCombo_->addItem("Rock (Procedural)", static_cast<int>(PlacementAssetKind::Rock));
    kindCombo_->addItem("Cube", static_cast<int>(PlacementAssetKind::Cube));
    kindCombo_->addItem("Sphere", static_cast<int>(PlacementAssetKind::Sphere));
    kindCombo_->addItem("Cylinder", static_cast<int>(PlacementAssetKind::Cylinder));
    kindCombo_->addItem("Custom Mesh / Prefab...", static_cast<int>(PlacementAssetKind::CustomPath));
    form->addRow("Asset", kindCombo_);

    auto* pathRow = new QHBoxLayout();
    customPathEdit_ = new QLineEdit();
    customPathEdit_->setPlaceholderText("Optional .obj / .glb / .fbx / .piprefab");
    auto* browseBtn = new QPushButton("Browse...");
    pathRow->addWidget(customPathEdit_, 1);
    pathRow->addWidget(browseBtn);
    form->addRow("Path", pathRow);

    randomYawCheck_ = new QCheckBox("Randomize Y Rotation");
    randomYawCheck_->setChecked(true);
    form->addRow("Rotation", randomYawCheck_);

    auto* scaleRow = new QHBoxLayout();
    scaleMinSpin_ = new QDoubleSpinBox();
    scaleMinSpin_->setRange(0.2, 5.0);
    scaleMinSpin_->setSingleStep(0.1);
    scaleMinSpin_->setValue(0.85);
    scaleMaxSpin_ = new QDoubleSpinBox();
    scaleMaxSpin_->setRange(0.2, 5.0);
    scaleMaxSpin_->setSingleStep(0.1);
    scaleMaxSpin_->setValue(1.25);
    scaleRow->addWidget(scaleMinSpin_);
    scaleRow->addWidget(new QLabel("to"));
    scaleRow->addWidget(scaleMaxSpin_);
    form->addRow("Scale Range", scaleRow);

    layout->addLayout(form);

    statusLabel_ = new QLabel("Ready. Enable Placement Mode and left-click to place props.");
    statusLabel_->setWordWrap(true);
    statusLabel_->setStyleSheet("QLabel { color: #94a3b8; font-size: 11px; }");
    layout->addWidget(statusLabel_);

    auto* closeBtn = new QPushButton("Close");
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    layout->addWidget(closeBtn);

    connect(activeCheck_, &QCheckBox::toggled, this, [this](bool on) { emit placementModeToggled(on); });
    connect(browseBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(
            this, "Select Mesh or Prefab", QString(),
            "Assets (*.obj *.glb *.gltf *.fbx *.piprefab);;All Files (*.*)");
        if (!p.isEmpty()) {
            customPathEdit_->setText(p);
            kindCombo_->setCurrentIndex(static_cast<int>(PlacementAssetKind::CustomPath));
        }
    });
}

bool AssetPlacementDialog::IsPlacementActive() const {
    return activeCheck_ && activeCheck_->isChecked();
}

void AssetPlacementDialog::SetPlacementActive(bool active) {
    if (activeCheck_) activeCheck_->setChecked(active);
}

PlacementAssetKind AssetPlacementDialog::AssetKind() const {
    return static_cast<PlacementAssetKind>(kindCombo_ ? kindCombo_->currentData().toInt() : 0);
}

QString AssetPlacementDialog::CustomPath() const {
    return customPathEdit_ ? customPathEdit_->text().trimmed() : QString();
}

bool AssetPlacementDialog::RandomYaw() const {
    return randomYawCheck_ && randomYawCheck_->isChecked();
}

float AssetPlacementDialog::ScaleMin() const {
    return scaleMinSpin_ ? static_cast<float>(scaleMinSpin_->value()) : 0.85f;
}

float AssetPlacementDialog::ScaleMax() const {
    return scaleMaxSpin_ ? static_cast<float>(scaleMaxSpin_->value()) : 1.25f;
}

void AssetPlacementDialog::SetStatusText(const QString& text) {
    if (statusLabel_) statusLabel_->setText(text);
}

void AssetPlacementDialog::closeEvent(QCloseEvent* event) {
    if (activeCheck_ && activeCheck_->isChecked()) {
        activeCheck_->setChecked(false);
    }
    QDialog::closeEvent(event);
}

} // namespace Pi
