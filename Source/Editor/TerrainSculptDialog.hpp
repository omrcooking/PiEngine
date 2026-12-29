#pragma once

#include "Core/TerrainSculptor.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace Pi {

class TerrainSculptDialog : public QDialog {
    Q_OBJECT

public:
    explicit TerrainSculptDialog(QWidget* parent = nullptr);

    bool IsSculptModeActive() const;
    SculptBrushMode BrushMode() const;
    float BrushRadius() const;
    float BrushStrength() const;
    void SetStatusText(const QString& text);

signals:
    void sculptModeToggled(bool active);
    void brushChanged();
    void erodeRequested(bool hydraulic);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QCheckBox* activeCheck_ = nullptr;
    QComboBox* modeCombo_ = nullptr;
    QDoubleSpinBox* radiusSpin_ = nullptr;
    QDoubleSpinBox* strengthSpin_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

} // namespace Pi
