#include "Editor/ProjectSettingsDialog.hpp"

#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>

namespace Pi {

bool ProjectSettingsDialog::LoadFromDir(const std::string& projectDir, ProjectSettingsData& outData) {
    if (projectDir.empty()) return false;
    const QString path = QDir(QString::fromStdString(projectDir)).filePath("project_settings.json");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) return false;
    const QJsonObject obj = doc.object();
    if (obj.contains("displayName")) outData.displayName = obj.value("displayName").toString().toStdString();
    if (obj.contains("startupScene")) outData.startupScene = obj.value("startupScene").toString().toStdString();
    if (obj.contains("gravityY")) outData.gravityY = static_cast<float>(obj.value("gravityY").toDouble(-9.81));
    if (obj.contains("msaaSamples")) outData.msaaSamples = static_cast<uint32_t>(obj.value("msaaSamples").toInt(4));
    if (obj.contains("dlssMode")) outData.dlssMode = static_cast<DlssMode>(std::clamp(obj.value("dlssMode").toInt(0), 0, 5));
    if (obj.contains("masterVolume")) outData.masterVolume = static_cast<float>(std::clamp(obj.value("masterVolume").toDouble(1.0), 0.0, 1.0));
    return true;
}

bool ProjectSettingsDialog::SaveToDir(const std::string& projectDir, const ProjectSettingsData& data, std::string& outError) {
    if (projectDir.empty()) {
        outError = "No active project directory.";
        return false;
    }
    QDir dir(QString::fromStdString(projectDir));
    const QString path = dir.filePath("project_settings.json");
    QJsonObject obj;
    obj.insert("displayName", QString::fromStdString(data.displayName));
    obj.insert("startupScene", QString::fromStdString(data.startupScene));
    obj.insert("gravityY", static_cast<double>(data.gravityY));
    obj.insert("msaaSamples", static_cast<int>(data.msaaSamples));
    obj.insert("dlssMode", static_cast<int>(data.dlssMode));
    obj.insert("masterVolume", static_cast<double>(data.masterVolume));

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        outError = "Failed to write " + path.toStdString();
        return false;
    }
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    f.close();

    // Sync project.piproj if present so Launcher reflects updated display name & startup scene.
    const QString projPath = dir.filePath("project.piproj");
    if (QFile::exists(projPath)) {
        QFile pf(projPath);
        if (pf.open(QIODevice::ReadOnly)) {
            const QJsonDocument pdoc = QJsonDocument::fromJson(pf.readAll());
            pf.close();
            if (pdoc.isObject()) {
                QJsonObject pobj = pdoc.object();
                if (!data.displayName.empty()) pobj.insert("name", QString::fromStdString(data.displayName));
                if (!data.startupScene.empty()) pobj.insert("startupScene", QString::fromStdString(data.startupScene));
                if (pf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    pf.write(QJsonDocument(pobj).toJson(QJsonDocument::Indented));
                    pf.close();
                }
            }
        }
    }
    return true;
}

ProjectSettingsDialog::ProjectSettingsDialog(
    const std::string& projectDir,
    const ProjectSettingsData& initial,
    bool dlssSupported,
    QWidget* parent)
    : QDialog(parent), projectDir_(projectDir) {
    setWindowTitle("Project Settings");
    setMinimumWidth(440);
    setStyleSheet(
        "QDialog { background:#11151d; color:#e5e7eb; }"
        "QLabel { color:#cbd5e1; }"
        "QLineEdit, QComboBox, QDoubleSpinBox { background:#0b0f17; color:#f1f5f9; border:1px solid #263042; border-radius:4px; padding:4px 8px; }"
        "QPushButton { background:#1e2636; color:#e5e7eb; border:none; border-radius:4px; padding:6px 14px; }"
        "QPushButton:hover { background:#2a354b; }"
        "QPushButton#primary { background:#3975d6; color:#ffffff; font-weight:600; }"
        "QPushButton#primary:hover { background:#4b85e4; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 14);
    root->setSpacing(12);

    auto* form = new QFormLayout();
    form->setSpacing(10);

    nameEdit_ = new QLineEdit(QString::fromStdString(initial.displayName));
    form->addRow("Project Name", nameEdit_);

    startupSceneCombo_ = new QComboBox();
    if (!projectDir.empty()) {
        QDir dir(QString::fromStdString(projectDir));
        for (const QString& s : dir.entryList({"*.piscene"}, QDir::Files, QDir::Name)) {
            startupSceneCombo_->addItem(s, s);
        }
        QDir scenesDir(dir.filePath("Scenes"));
        if (scenesDir.exists()) {
            for (const QString& s : scenesDir.entryList({"*.piscene"}, QDir::Files, QDir::Name)) {
                const QString rel = dir.relativeFilePath(scenesDir.filePath(s)).replace('\\', '/');
                if (startupSceneCombo_->findData(rel) < 0) startupSceneCombo_->addItem(rel, rel);
            }
        }
    }
    if (!initial.startupScene.empty()) {
        QString initRel = QString::fromStdString(initial.startupScene).replace('\\', '/');
        if (!projectDir.empty() && QFileInfo(initRel).isAbsolute()) {
            initRel = QDir(QString::fromStdString(projectDir)).relativeFilePath(initRel).replace('\\', '/');
        }
        int idx = startupSceneCombo_->findData(initRel);
        if (idx < 0) {
            const QString base = QFileInfo(initRel).fileName();
            for (int i = 0; i < startupSceneCombo_->count(); ++i) {
                if (QFileInfo(startupSceneCombo_->itemData(i).toString()).fileName() == base) { idx = i; break; }
            }
        }
        if (idx < 0 && startupSceneCombo_->count() == 0) {
            startupSceneCombo_->addItem(initRel, initRel);
            idx = 0;
        }
        if (idx >= 0) startupSceneCombo_->setCurrentIndex(idx);
    }
    form->addRow("Startup Scene", startupSceneCombo_);

    gravitySpin_ = new QDoubleSpinBox();
    gravitySpin_->setRange(-40.0, 40.0);
    gravitySpin_->setSingleStep(0.5);
    gravitySpin_->setDecimals(2);
    gravitySpin_->setValue(initial.gravityY);
    gravitySpin_->setSuffix(" m/s²");
    form->addRow("Physics Gravity Y", gravitySpin_);

    msaaCombo_ = new QComboBox();
    msaaCombo_->addItem("Off (1x)", 1);
    msaaCombo_->addItem("2x MSAA", 2);
    msaaCombo_->addItem("4x MSAA", 4);
    msaaCombo_->addItem("8x MSAA", 8);
    msaaCombo_->addItem("16x MSAA", 16);
    const int msaaIdx = msaaCombo_->findData(static_cast<int>(initial.msaaSamples));
    msaaCombo_->setCurrentIndex(msaaIdx >= 0 ? msaaIdx : 2);
    form->addRow("Anti-Aliasing", msaaCombo_);

    dlssCombo_ = new QComboBox();
    dlssCombo_->addItem("Off", static_cast<int>(DlssMode::Off));
    dlssCombo_->addItem("DLAA", static_cast<int>(DlssMode::DLAA));
    dlssCombo_->addItem("Quality", static_cast<int>(DlssMode::Quality));
    dlssCombo_->addItem("Balanced", static_cast<int>(DlssMode::Balanced));
    dlssCombo_->addItem("Performance", static_cast<int>(DlssMode::Performance));
    dlssCombo_->addItem("Ultra Performance", static_cast<int>(DlssMode::UltraPerformance));
    dlssCombo_->setCurrentIndex(std::clamp(static_cast<int>(initial.dlssMode), 0, 5));
    dlssCombo_->setEnabled(dlssSupported);
    if (!dlssSupported) dlssCombo_->setToolTip("NVIDIA DLSS unavailable on this adapter.");
    form->addRow("DLSS Mode", dlssCombo_);

    auto* volRow = new QHBoxLayout();
    volumeSlider_ = new QSlider(Qt::Horizontal);
    volumeSlider_->setRange(0, 100);
    volumeSlider_->setValue(std::clamp(static_cast<int>(initial.masterVolume * 100.0f + 0.5f), 0, 100));
    volumeLabel_ = new QLabel(QString("%1%").arg(volumeSlider_->value()));
    volumeLabel_->setMinimumWidth(38);
    connect(volumeSlider_, &QSlider::valueChanged, this, [this](int val) {
        volumeLabel_->setText(QString("%1%").arg(val));
    });
    volRow->addWidget(volumeSlider_, 1);
    volRow->addWidget(volumeLabel_);
    form->addRow("Master Volume", volRow);

    root->addLayout(form);

    auto* btns = new QHBoxLayout();
    btns->addStretch(1);
    auto* cancelBtn = new QPushButton("Cancel");
    auto* saveBtn = new QPushButton("Save & Apply");
    saveBtn->setObjectName("primary");
    btns->addWidget(cancelBtn);
    btns->addWidget(saveBtn);
    root->addLayout(btns);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, this, &QDialog::accept);
}

ProjectSettingsData ProjectSettingsDialog::Settings() const {
    ProjectSettingsData d;
    d.displayName = nameEdit_->text().trimmed().toStdString();
    d.startupScene = startupSceneCombo_->currentData().toString().toStdString();
    d.gravityY = static_cast<float>(gravitySpin_->value());
    d.msaaSamples = static_cast<uint32_t>(msaaCombo_->currentData().toInt());
    d.dlssMode = static_cast<DlssMode>(dlssCombo_->currentData().toInt());
    d.masterVolume = static_cast<float>(volumeSlider_->value()) / 100.0f;
    return d;
}

} // namespace Pi
