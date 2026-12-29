#pragma once

#include "Core/DLSSContext.hpp"

#include <QDialog>
#include <QString>

#include <cstdint>
#include <string>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSlider;
class QLabel;

namespace Pi {

struct ProjectSettingsData {
    std::string displayName;
    std::string startupScene;
    float gravityY = -9.81f;
    uint32_t msaaSamples = 4;
    DlssMode dlssMode = DlssMode::Off;
    float masterVolume = 1.0f;
};

class ProjectSettingsDialog : public QDialog {
    Q_OBJECT

public:
    ProjectSettingsDialog(
        const std::string& projectDir,
        const ProjectSettingsData& initial,
        bool dlssSupported,
        QWidget* parent = nullptr);

    ProjectSettingsData Settings() const;

    static bool LoadFromDir(const std::string& projectDir, ProjectSettingsData& outData);
    static bool SaveToDir(const std::string& projectDir, const ProjectSettingsData& data, std::string& outError);

private:
    std::string projectDir_;
    QLineEdit* nameEdit_ = nullptr;
    QComboBox* startupSceneCombo_ = nullptr;
    QDoubleSpinBox* gravitySpin_ = nullptr;
    QComboBox* msaaCombo_ = nullptr;
    QComboBox* dlssCombo_ = nullptr;
    QSlider* volumeSlider_ = nullptr;
    QLabel* volumeLabel_ = nullptr;
};

} // namespace Pi
