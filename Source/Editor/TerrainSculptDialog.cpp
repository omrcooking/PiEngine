#include "Editor/TerrainSculptDialog.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace Pi {

TerrainSculptDialog::TerrainSculptDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle("Terrain Sculpt Brush");
    setMinimumWidth(330);
    setWindowFlag(Qt::Tool, true);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    activeCheck_ = new QCheckBox("Sculpt Mode Active (Left-Click / Drag on Terrain)");
    activeCheck_->setStyleSheet("QCheckBox { font-weight: 600; color: #e2e8f0; }");
    layout->addWidget(activeCheck_);

    auto* form = new QFormLayout();
    form->setSpacing(8);

    modeCombo_ = new QComboBox();
    modeCombo_->addItem("Raise", static_cast<int>(SculptBrushMode::Raise));
    modeCombo_->addItem("Lower", static_cast<int>(SculptBrushMode::Lower));
    modeCombo_->addItem("Smooth", static_cast<int>(SculptBrushMode::Smooth));
    modeCombo_->addItem("Flatten", static_cast<int>(SculptBrushMode::Flatten));
    form->addRow("Brush Mode", modeCombo_);

    radiusSpin_ = new QDoubleSpinBox();
    radiusSpin_->setRange(1.0, 40.0);
    radiusSpin_->setSingleStep(1.0);
    radiusSpin_->setValue(10.0);
    radiusSpin_->setSuffix(" m");
    form->addRow("Radius", radiusSpin_);

    strengthSpin_ = new QDoubleSpinBox();
    strengthSpin_->setRange(0.2, 15.0);
    strengthSpin_->setSingleStep(0.5);
    strengthSpin_->setValue(3.5);
    form->addRow("Strength", strengthSpin_);

    layout->addLayout(form);

    auto* erodeRow = new QHBoxLayout();
    auto* hydroBtn = new QPushButton("Hydraulic Erosion");
    auto* thermBtn = new QPushButton("Thermal Erosion");
    connect(hydroBtn, &QPushButton::clicked, this, [this]() { emit erodeRequested(true); });
    connect(thermBtn, &QPushButton::clicked, this, [this]() { emit erodeRequested(false); });
    erodeRow->addWidget(hydroBtn);
    erodeRow->addWidget(thermBtn);
    layout->addLayout(erodeRow);

    statusLabel_ = new QLabel("Ready. Select Sculpt Mode to paint directly on terrain.");
    statusLabel_->setWordWrap(true);
    statusLabel_->setStyleSheet("QLabel { color: #94a3b8; font-size: 11px; }");
    layout->addWidget(statusLabel_);

    auto* closeBtn = new QPushButton("Close");
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    layout->addWidget(closeBtn);

    connect(activeCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        emit sculptModeToggled(checked);
        emit brushChanged();
    });
    connect(modeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { emit brushChanged(); });
    connect(radiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { emit brushChanged(); });
    connect(strengthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { emit brushChanged(); });
}

bool TerrainSculptDialog::IsSculptModeActive() const {
    return activeCheck_ && activeCheck_->isChecked();
}

SculptBrushMode TerrainSculptDialog::BrushMode() const {
    return static_cast<SculptBrushMode>(modeCombo_ ? modeCombo_->currentData().toInt() : 0);
}

float TerrainSculptDialog::BrushRadius() const {
    return radiusSpin_ ? static_cast<float>(radiusSpin_->value()) : 10.0f;
}

float TerrainSculptDialog::BrushStrength() const {
    return strengthSpin_ ? static_cast<float>(strengthSpin_->value()) : 3.5f;
}

void TerrainSculptDialog::SetStatusText(const QString& text) {
    if (statusLabel_) statusLabel_->setText(text);
}

void TerrainSculptDialog::closeEvent(QCloseEvent* event) {
    if (activeCheck_ && activeCheck_->isChecked()) {
        activeCheck_->setChecked(false);
    }
    QDialog::closeEvent(event);
}

} // namespace Pi
