#pragma once

#include "Core/Scene.hpp"

#include <QDialog>
#include <QImage>
#include <QPoint>
#include <QString>
#include <QWidget>

class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;

namespace Pi {

// Real-time Cook-Torrance GGX PBR material preview sphere rendered on a dark #0c0d0c studio backdrop.
// Drag with the left mouse button to orbit the preview light direction.
class MaterialPreviewWidget : public QWidget {
    Q_OBJECT

public:
    explicit MaterialPreviewWidget(QWidget* parent = nullptr);

    void SetMaterial(const MaterialComponent& mat, const QString& projectRoot = QString());
    const MaterialComponent& Material() const { return material_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void RenderSphere();
    QString ResolveTexturePath(const std::string& rawPath) const;

    MaterialComponent material_{};
    QString projectRoot_;
    QString cachedTexPath_;
    QImage cachedTexImage_;
    QImage renderedImage_;

    float lightYawDeg_ = 38.0f;
    float lightPitchDeg_ = 32.0f;
    bool dragging_ = false;
    QPoint lastPos_;
};

// Interactive dark-themed PBR Material Viewer & Editor dialog (works for selected entity or .pimat files).
class MaterialViewerDialog : public QDialog {
    Q_OBJECT

public:
    MaterialViewerDialog(
        const MaterialComponent& initialMat,
        const QString& projectRoot,
        const QString& pimatPath = QString(),
        QWidget* parent = nullptr);

    const MaterialComponent& ResultMaterial() const { return material_; }
    bool ApplyRequested() const { return applyRequested_; }

signals:
    void materialChanged(const MaterialComponent& mat);

private:
    void UpdateColorButtons();
    void RefreshPreview();
    void OnPickBaseColor();
    void OnPickEmissiveColor();
    void OnBrowseTexture();
    void OnSavePimat();

    MaterialComponent material_{};
    QString projectRoot_;
    QString pimatPath_;
    bool applyRequested_ = false;

    MaterialPreviewWidget* preview_ = nullptr;
    QPushButton* baseColorBtn_ = nullptr;
    QSlider* roughSlider_ = nullptr;
    QDoubleSpinBox* roughSpin_ = nullptr;
    QSlider* metalSlider_ = nullptr;
    QDoubleSpinBox* metalSpin_ = nullptr;
    QPushButton* emissiveColorBtn_ = nullptr;
    QSlider* emissiveSlider_ = nullptr;
    QDoubleSpinBox* emissiveSpin_ = nullptr;
    QLineEdit* textureEdit_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

} // namespace Pi
