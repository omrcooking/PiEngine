#include "Editor/MaterialPreviewWidget.hpp"

#include "Core/MaterialAsset.hpp"

#include <QColorDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Pi {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;

struct Vec3f {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline Vec3f operator+(Vec3f a, Vec3f b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3f operator-(Vec3f a, Vec3f b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3f operator*(Vec3f a, Vec3f b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3f operator*(Vec3f a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec3f a, Vec3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3f Normalize(Vec3f v) {
    const float len = std::sqrt(Dot(v, v));
    return len > 1e-6f ? Vec3f{v.x / len, v.y / len, v.z / len} : Vec3f{0.0f, 1.0f, 0.0f};
}
inline float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline Vec3f Mix(Vec3f a, Vec3f b, float t) { return a * (1.0f - t) + b * t; }

inline float DistGGX(float NdotH, float roughness) {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float d = (NdotH * NdotH) * (a2 - 1.0f) + 1.0f;
    return a2 / std::max(kPi * d * d, 1e-5f);
}

inline float GeomSchlickGGX(float NdotV, float roughness) {
    const float r = roughness + 1.0f;
    const float k = (r * r) / 8.0f;
    return NdotV / std::max(NdotV * (1.0f - k) + k, 1e-5f);
}

inline Vec3f FresnelSchlick(float cosTheta, Vec3f F0) {
    const float f = std::pow(Clamp01(1.0f - cosTheta), 5.0f);
    return {
        F0.x + (1.0f - F0.x) * f,
        F0.y + (1.0f - F0.y) * f,
        F0.z + (1.0f - F0.z) * f
    };
}

inline float Aces(float x) {
    return Clamp01((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

inline QColor ToQColor(const std::array<float, 3>& c) {
    return QColor(
        std::clamp(static_cast<int>(c[0] * 255.0f + 0.5f), 0, 255),
        std::clamp(static_cast<int>(c[1] * 255.0f + 0.5f), 0, 255),
        std::clamp(static_cast<int>(c[2] * 255.0f + 0.5f), 0, 255));
}

void StyleSwatchButton(QPushButton* btn, const QColor& c) {
    const bool light = c.lightnessF() > 0.55;
    btn->setText(c.name().toUpper());
    btn->setStyleSheet(QString(
        "QPushButton { background: %1; color: %2; border: 1px solid #30343a; border-radius: 6px; padding: 4px 10px; font-weight: 600; }")
        .arg(c.name(), light ? "#111214" : "#eef0f3"));
}

} // namespace

MaterialPreviewWidget::MaterialPreviewWidget(QWidget* parent)
    : QWidget(parent) {
    setMinimumSize(96, 96);
    setCursor(Qt::OpenHandCursor);
    setToolTip("Drag to orbit preview light");
}

QString MaterialPreviewWidget::ResolveTexturePath(const std::string& rawPath) const {
    if (rawPath.empty()) return QString();
    const QString q = QDir::cleanPath(QDir::fromNativeSeparators(QString::fromStdString(rawPath)));
    if (QFileInfo(q).isAbsolute() && QFileInfo::exists(q)) return q;
    if (!projectRoot_.isEmpty()) {
        const QString cand = QDir::cleanPath(QDir(projectRoot_).filePath(q));
        if (QFileInfo::exists(cand)) return cand;
    }
    if (QFileInfo::exists(q)) return QFileInfo(q).absoluteFilePath();
    return QString();
}

void MaterialPreviewWidget::SetMaterial(const MaterialComponent& mat, const QString& projectRoot) {
    material_ = mat;
    if (!projectRoot.isEmpty()) projectRoot_ = projectRoot;

    const QString resolved = ResolveTexturePath(material_.texturePath);
    if (resolved != cachedTexPath_) {
        cachedTexPath_ = resolved;
        cachedTexImage_ = QImage();
        if (!resolved.isEmpty()) {
            QImage loaded(resolved);
            if (!loaded.isNull()) {
                if (loaded.width() > 512 || loaded.height() > 512) {
                    loaded = loaded.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
                cachedTexImage_ = loaded.convertToFormat(QImage::Format_RGB32);
            }
        }
    }

    RenderSphere();
    update();
}

void MaterialPreviewWidget::RenderSphere() {
    const int side = std::clamp(std::min(width(), height()), 64, 320);
    if (renderedImage_.width() != side || renderedImage_.height() != side) {
        renderedImage_ = QImage(side, side, QImage::Format_RGB32);
    }

    const Vec3f baseSrgb{
        Clamp01(material_.baseColor[0]),
        Clamp01(material_.baseColor[1]),
        Clamp01(material_.baseColor[2])
    };
    const Vec3f baseLin{
        std::pow(baseSrgb.x, 2.2f),
        std::pow(baseSrgb.y, 2.2f),
        std::pow(baseSrgb.z, 2.2f)
    };
    const float roughness = std::clamp(material_.roughness, 0.04f, 1.0f);
    const float metallic = Clamp01(material_.metallic);
    const Vec3f emissive{
        material_.emissiveColor[0] * material_.emissiveIntensity,
        material_.emissiveColor[1] * material_.emissiveIntensity,
        material_.emissiveColor[2] * material_.emissiveIntensity
    };

    const float yaw = lightYawDeg_ * kDeg2Rad;
    const float pitch = lightPitchDeg_ * kDeg2Rad;
    const Vec3f L = Normalize({std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)});
    const Vec3f V{0.0f, 0.0f, 1.0f};
    const Vec3f H = Normalize(V + L);

    const bool hasTex = !cachedTexImage_.isNull();
    const int texW = cachedTexImage_.width();
    const int texH = cachedTexImage_.height();

    const float radius = 0.84f;
    const float invHalf = 2.0f / static_cast<float>(side);

    for (int py = 0; py < side; ++py) {
        QRgb* row = reinterpret_cast<QRgb*>(renderedImage_.scanLine(py));
        const float nyScreen = 1.0f - (static_cast<float>(py) + 0.5f) * invHalf;
        for (int px = 0; px < side; ++px) {
            const float nxScreen = (static_cast<float>(px) + 0.5f) * invHalf - 1.0f;
            const float sx = nxScreen / radius;
            const float sy = nyScreen / radius;
            const float r2 = sx * sx + sy * sy;

            // Subtle dark #0c0d0c studio background
            const float vig = Clamp01(1.0f - 0.14f * (nxScreen * nxScreen + nyScreen * nyScreen));
            Vec3f bg{0.047f * vig, 0.051f * vig, 0.047f * vig};

            if (r2 > 1.0f) {
                row[px] = qRgb(static_cast<int>(bg.x * 255.0f), static_cast<int>(bg.y * 255.0f), static_cast<int>(bg.z * 255.0f));
                continue;
            }

            const float sz = std::sqrt(std::max(0.0f, 1.0f - r2));
            const Vec3f N{sx, sy, sz};

            Vec3f albedo = baseLin;
            if (hasTex) {
                const float u = 0.5f + std::atan2(N.x, N.z) / (2.0f * kPi);
                const float v = 0.5f - std::asin(std::clamp(N.y, -1.0f, 1.0f)) / kPi;
                const int tx = std::clamp(static_cast<int>(u * texW), 0, texW - 1);
                const int ty = std::clamp(static_cast<int>(v * texH), 0, texH - 1);
                const QRgb pxCol = cachedTexImage_.pixel(tx, ty);
                const float tr = std::pow(qRed(pxCol) / 255.0f, 2.2f);
                const float tg = std::pow(qGreen(pxCol) / 255.0f, 2.2f);
                const float tb = std::pow(qBlue(pxCol) / 255.0f, 2.2f);
                albedo = {baseLin.x * tr, baseLin.y * tg, baseLin.z * tb};
            }

            const Vec3f F0 = Mix({0.04f, 0.04f, 0.04f}, albedo, metallic);
            const float NdotL = std::max(Dot(N, L), 0.0f);
            const float NdotV = std::max(Dot(N, V), 0.0f);
            const float NdotH = std::max(Dot(N, H), 0.0f);
            const float HdotV = std::max(Dot(H, V), 0.0f);

            const float D = DistGGX(NdotH, roughness);
            const float G = GeomSchlickGGX(NdotV, roughness) * GeomSchlickGGX(NdotL, roughness);
            const Vec3f F = FresnelSchlick(HdotV, F0);
            const float denom = std::max(4.0f * NdotV * NdotL, 1e-4f);
            const Vec3f spec = F * ((D * G) / denom);
            const Vec3f kD{(1.0f - F.x) * (1.0f - metallic), (1.0f - F.y) * (1.0f - metallic), (1.0f - F.z) * (1.0f - metallic)};

            const Vec3f sunColor{3.2f, 3.05f, 2.85f};
            const Vec3f Lo = (kD * albedo * (1.0f / kPi) + spec) * sunColor * NdotL;

            // Studio hemisphere ambient + subtle sky specular reflection
            const float hemi = 0.5f + 0.5f * N.y;
            const Vec3f skyAmb = Mix({0.14f, 0.15f, 0.17f}, {0.48f, 0.58f, 0.78f}, hemi);
            const float ry = std::clamp(2.0f * NdotV * N.y, -1.0f, 1.0f);
            const Vec3f envRefl = Mix({0.09f, 0.10f, 0.12f}, {0.58f, 0.72f, 0.94f}, Clamp01(ry * 0.5f + 0.5f));
            const Vec3f Fenv = FresnelSchlick(NdotV, F0);
            const Vec3f ambient = skyAmb * albedo * (1.0f - metallic) * 0.65f +
                                  envRefl * Fenv * (1.0f - roughness * 0.72f) * 0.9f;

            // Subtle Fresnel rim for silhouette clarity
            const float rim = std::pow(Clamp01(1.0f - NdotV), 4.0f) * 0.25f;
            Vec3f lin = ambient + Lo + emissive + Vec3f{rim * 0.45f, rim * 0.60f, rim * 0.85f};

            // ACES Filmic + gamma 2.2
            float cr = std::pow(Aces(lin.x), 1.0f / 2.2f);
            float cg = std::pow(Aces(lin.y), 1.0f / 2.2f);
            float cb = std::pow(Aces(lin.z), 1.0f / 2.2f);

            // Antialiased sphere edge
            const float edgeAlpha = Clamp01((1.0f - std::sqrt(r2)) * static_cast<float>(side) * 0.4f);
            cr = bg.x * (1.0f - edgeAlpha) + cr * edgeAlpha;
            cg = bg.y * (1.0f - edgeAlpha) + cg * edgeAlpha;
            cb = bg.z * (1.0f - edgeAlpha) + cb * edgeAlpha;

            row[px] = qRgb(
                std::clamp(static_cast<int>(cr * 255.0f + 0.5f), 0, 255),
                std::clamp(static_cast<int>(cg * 255.0f + 0.5f), 0, 255),
                std::clamp(static_cast<int>(cb * 255.0f + 0.5f), 0, 255));
        }
    }
}

void MaterialPreviewWidget::paintEvent(QPaintEvent*) {
    if (renderedImage_.isNull()) RenderSphere();
    QPainter p(this);
    p.fillRect(rect(), QColor("#0c0d0c"));
    const int side = std::min(width(), height());
    const int x = (width() - side) / 2;
    const int y = (height() - side) / 2;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(QRect(x, y, side, side), renderedImage_);
    p.setPen(QColor("#26282a"));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 6, 6);
}

void MaterialPreviewWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    RenderSphere();
}

void MaterialPreviewWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        lastPos_ = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void MaterialPreviewWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) return;
    const QPoint d = event->pos() - lastPos_;
    lastPos_ = event->pos();
    lightYawDeg_ += static_cast<float>(d.x()) * 0.9f;
    lightPitchDeg_ = std::clamp(lightPitchDeg_ - static_cast<float>(d.y()) * 0.7f, -75.0f, 80.0f);
    RenderSphere();
    update();
}

void MaterialPreviewWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        setCursor(Qt::OpenHandCursor);
    }
}

MaterialViewerDialog::MaterialViewerDialog(
    const MaterialComponent& initialMat,
    const QString& projectRoot,
    const QString& pimatPath,
    QWidget* parent)
    : QDialog(parent),
      material_(initialMat),
      projectRoot_(projectRoot),
      pimatPath_(pimatPath) {
    setWindowTitle(pimatPath.isEmpty() ? "Material Viewer" : ("Material Viewer — " + QFileInfo(pimatPath).fileName()));
    setMinimumSize(460, 560);
    setStyleSheet(
        "QDialog { background: #0c0d0c; color: #eef0f3; }"
        "QLabel { color: #b5bcc7; font-size: 12px; }"
        "QLineEdit, QDoubleSpinBox { background: #1a1a1a; color: #eef0f3; border: 1px solid #26282a; border-radius: 6px; padding: 4px 8px; }"
        "QPushButton { background: #1a1a1a; color: #eef0f3; border: 1px solid #26282a; border-radius: 6px; padding: 6px 12px; font-weight: 600; }"
        "QPushButton:hover { background: #252729; }"
        "QPushButton#primaryBtn { background: #3975d6; border-color: #3975d6; color: #ffffff; }"
        "QPushButton#primaryBtn:hover { background: #4987eb; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(12);

    auto* previewWrap = new QHBoxLayout();
    preview_ = new MaterialPreviewWidget(this);
    preview_->setFixedSize(240, 240);
    previewWrap->addStretch(1);
    previewWrap->addWidget(preview_);
    previewWrap->addStretch(1);
    root->addLayout(previewWrap);

    auto* hint = new QLabel("Drag the sphere to orbit preview lighting");
    hint->setAlignment(Qt::AlignCenter);
    hint->setStyleSheet("color: #6f7785; font-size: 11px;");
    root->addWidget(hint);

    auto* form = new QFormLayout();
    form->setSpacing(9);

    baseColorBtn_ = new QPushButton();
    connect(baseColorBtn_, &QPushButton::clicked, this, &MaterialViewerDialog::OnPickBaseColor);
    form->addRow("Base Color", baseColorBtn_);

    auto makeSliderRow = [](QSlider*& slider, QDoubleSpinBox*& spin, double minV, double maxV, double step, double val) {
        auto* row = new QWidget();
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(8);
        slider = new QSlider(Qt::Horizontal);
        slider->setRange(static_cast<int>(minV * 100.0), static_cast<int>(maxV * 100.0));
        slider->setValue(static_cast<int>(val * 100.0));
        spin = new QDoubleSpinBox();
        spin->setRange(minV, maxV);
        spin->setSingleStep(step);
        spin->setDecimals(2);
        spin->setValue(val);
        spin->setFixedWidth(64);
        hl->addWidget(slider, 1);
        hl->addWidget(spin);
        return row;
    };

    form->addRow("Roughness", makeSliderRow(roughSlider_, roughSpin_, 0.04, 1.0, 0.02, material_.roughness));
    form->addRow("Metallic", makeSliderRow(metalSlider_, metalSpin_, 0.0, 1.0, 0.02, material_.metallic));

    emissiveColorBtn_ = new QPushButton();
    connect(emissiveColorBtn_, &QPushButton::clicked, this, &MaterialViewerDialog::OnPickEmissiveColor);
    form->addRow("Emissive Color", emissiveColorBtn_);

    form->addRow("Emissive Power", makeSliderRow(emissiveSlider_, emissiveSpin_, 0.0, 10.0, 0.1, material_.emissiveIntensity));

    auto* texRow = new QHBoxLayout();
    texRow->setSpacing(6);
    textureEdit_ = new QLineEdit(QString::fromStdString(material_.texturePath));
    auto* browseBtn = new QPushButton("Browse...");
    connect(browseBtn, &QPushButton::clicked, this, &MaterialViewerDialog::OnBrowseTexture);
    connect(textureEdit_, &QLineEdit::editingFinished, this, [this]() {
        material_.texturePath = textureEdit_->text().trimmed().toStdString();
        RefreshPreview();
    });
    texRow->addWidget(textureEdit_, 1);
    texRow->addWidget(browseBtn);
    form->addRow("Albedo Texture", texRow);
    root->addLayout(form);

    statusLabel_ = new QLabel();
    statusLabel_->setStyleSheet("color: #7c8698; font-size: 11px;");
    statusLabel_->setWordWrap(true);
    root->addWidget(statusLabel_);

    auto* btns = new QHBoxLayout();
    auto* saveBtn = new QPushButton("Save .pimat...");
    auto* applyBtn = new QPushButton("Apply to Selected");
    applyBtn->setObjectName("primaryBtn");
    auto* closeBtn = new QPushButton("Close");
    connect(saveBtn, &QPushButton::clicked, this, &MaterialViewerDialog::OnSavePimat);
    connect(applyBtn, &QPushButton::clicked, this, [this]() {
        applyRequested_ = true;
        accept();
    });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    btns->addWidget(saveBtn);
    btns->addStretch(1);
    btns->addWidget(closeBtn);
    btns->addWidget(applyBtn);
    root->addLayout(btns);

    // Sync sliders <-> spinboxes
    connect(roughSlider_, &QSlider::valueChanged, this, [this](int v) { roughSpin_->setValue(v / 100.0); });
    connect(roughSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (roughSlider_->value() != static_cast<int>(v * 100.0 + 0.5)) roughSlider_->setValue(static_cast<int>(v * 100.0 + 0.5));
        material_.roughness = static_cast<float>(v);
        RefreshPreview();
    });
    connect(metalSlider_, &QSlider::valueChanged, this, [this](int v) { metalSpin_->setValue(v / 100.0); });
    connect(metalSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (metalSlider_->value() != static_cast<int>(v * 100.0 + 0.5)) metalSlider_->setValue(static_cast<int>(v * 100.0 + 0.5));
        material_.metallic = static_cast<float>(v);
        RefreshPreview();
    });
    connect(emissiveSlider_, &QSlider::valueChanged, this, [this](int v) { emissiveSpin_->setValue(v / 100.0); });
    connect(emissiveSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (emissiveSlider_->value() != static_cast<int>(v * 100.0 + 0.5)) emissiveSlider_->setValue(static_cast<int>(v * 100.0 + 0.5));
        material_.emissiveIntensity = static_cast<float>(v);
        RefreshPreview();
    });

    UpdateColorButtons();
    RefreshPreview();
}

void MaterialViewerDialog::UpdateColorButtons() {
    StyleSwatchButton(baseColorBtn_, ToQColor(material_.baseColor));
    StyleSwatchButton(emissiveColorBtn_, ToQColor(material_.emissiveColor));
}

void MaterialViewerDialog::RefreshPreview() {
    preview_->SetMaterial(material_, projectRoot_);
    emit materialChanged(material_);
}

void MaterialViewerDialog::OnPickBaseColor() {
    const QColor c = QColorDialog::getColor(ToQColor(material_.baseColor), this, "Base Color");
    if (c.isValid()) {
        material_.baseColor = {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF())};
        UpdateColorButtons();
        RefreshPreview();
    }
}

void MaterialViewerDialog::OnPickEmissiveColor() {
    const QColor c = QColorDialog::getColor(ToQColor(material_.emissiveColor), this, "Emissive Color");
    if (c.isValid()) {
        material_.emissiveColor = {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF())};
        UpdateColorButtons();
        RefreshPreview();
    }
}

void MaterialViewerDialog::OnBrowseTexture() {
    const QString f = QFileDialog::getOpenFileName(this, "Select Albedo Texture", projectRoot_, "Images (*.png *.jpg *.jpeg *.bmp *.tga)");
    if (!f.isEmpty()) {
        textureEdit_->setText(QDir::cleanPath(f));
        material_.texturePath = QDir::cleanPath(f).toStdString();
        RefreshPreview();
    }
}

void MaterialViewerDialog::OnSavePimat() {
    QString target = pimatPath_;
    if (target.isEmpty()) {
        const QString defDir = projectRoot_.isEmpty() ? QDir::currentPath() : QDir(projectRoot_).filePath("Materials");
        QDir().mkpath(defDir);
        target = QFileDialog::getSaveFileName(this, "Save Material Asset", defDir, "Pi Material (*.pimat)");
    }
    if (target.isEmpty()) return;
    if (!target.endsWith(".pimat", Qt::CaseInsensitive)) target += ".pimat";

    std::string err;
    if (MaterialAsset::SaveToFile(material_, target.toStdString(), err)) {
        pimatPath_ = target;
        statusLabel_->setText("Saved: " + target);
    } else {
        statusLabel_->setText("Save failed: " + QString::fromStdString(err));
    }
}

} // namespace Pi
