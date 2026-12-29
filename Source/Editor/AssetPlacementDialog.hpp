#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;

namespace Pi {

enum class PlacementAssetKind : int {
    PineTree = 0,
    Rock = 1,
    Cube = 2,
    Sphere = 3,
    Cylinder = 4,
    CustomPath = 5
};

class AssetPlacementDialog : public QDialog {
    Q_OBJECT

public:
    explicit AssetPlacementDialog(QWidget* parent = nullptr);

    bool IsPlacementActive() const;
    void SetPlacementActive(bool active);
    PlacementAssetKind AssetKind() const;
    QString CustomPath() const;
    bool RandomYaw() const;
    float ScaleMin() const;
    float ScaleMax() const;
    void SetStatusText(const QString& text);

signals:
    void placementModeToggled(bool active);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QCheckBox* activeCheck_ = nullptr;
    QComboBox* kindCombo_ = nullptr;
    QLineEdit* customPathEdit_ = nullptr;
    QCheckBox* randomYawCheck_ = nullptr;
    QDoubleSpinBox* scaleMinSpin_ = nullptr;
    QDoubleSpinBox* scaleMaxSpin_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

} // namespace Pi
