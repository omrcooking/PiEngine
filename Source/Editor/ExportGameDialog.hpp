#pragma once

#include <QDialog>
#include <QString>
#include <QTimer>
#include <chrono>
#include <cstdint>
#include <thread>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace Pi {

enum class ExportTargetPlatform : uint8_t {
    Windows = 0,
    Android = 1,
    Linux   = 2,
    MacOS   = 3
};

inline const char* ExportPlatformName(ExportTargetPlatform p) {
    switch (p) {
    case ExportTargetPlatform::Windows: return "Windows";
    case ExportTargetPlatform::Android: return "Android";
    case ExportTargetPlatform::Linux:   return "Linux";
    case ExportTargetPlatform::MacOS:   return "macOS";
    default:                            return "Windows";
    }
}

inline ExportTargetPlatform ParseExportPlatform(const QString& raw) {
    const QString s = raw.trimmed().toLower();
    if (s == "android" || s == "apk") return ExportTargetPlatform::Android;
    if (s == "linux" || s == "elf")   return ExportTargetPlatform::Linux;
    if (s == "macos" || s == "mac" || s == "darwin" || s == "osx") return ExportTargetPlatform::MacOS;
    return ExportTargetPlatform::Windows;
}

struct ExportConfig {
    QString gameTitle;
    QString outputDir;
    QString startupScenePath;
    QString projectRootDir;
    ExportTargetPlatform targetPlatform = ExportTargetPlatform::Windows;
    QString androidPackageId = "com.piengine.game";
    bool androidBuildApk = false;
    uint32_t width = 1280;
    uint32_t height = 720;
    bool fullscreen = false;
    uint32_t msaaSamples = 4;
    QString compilingText = "Compiling Shaders...";
    QString loadingText = "Loading Shaders...";
    QString loadingBgColor = "#0B0E15";
    QString loadingAccentColor = "#3975d6";
    QString loadingBgImagePath;
};

bool ExportStandaloneGame(const ExportConfig& cfg, QString& outExePath, QString& outError);

class ExportGameDialog : public QDialog {
    Q_OBJECT

public:
    ExportGameDialog(
        const QString& defaultTitle,
        const QString& startupScenePath,
        const QString& projectRootDir,
        QWidget* parent = nullptr);
    ~ExportGameDialog() override;

private slots:
    void OnBrowseOutput();
    void OnBrowseScene();
    void OnBrowseBgImage();
    void OnClearBgImage();
    void OnPickBgColor();
    void OnPickAccentColor();
    void OnExportClicked();
    void OnOpenOutputFolder();

private:
    void PopulateProjectScenes(const QString& preferredScene);
    void ApplyColorSwatch(QPushButton* btn, const QString& hexColor);
    void LoadProjectExportSettings();
    void SaveProjectExportSettings() const;

    QString startupScenePath_;
    QString projectRootDir_;
    QString lastExportDir_;
    QString bgColorHex_ = "#0B0E15";
    QString accentColorHex_ = "#3975d6";

    QLineEdit* titleEdit_ = nullptr;
    QComboBox* platformCombo_ = nullptr;
    QLineEdit* androidPkgEdit_ = nullptr;
    QLabel* androidPkgLabel_ = nullptr;
    QCheckBox* androidBuildApkCheck_ = nullptr;
    QLabel* androidBuildApkLabel_ = nullptr;
    QLabel* androidToolchainLabel_ = nullptr;
    QComboBox* sceneCombo_ = nullptr;
    QLineEdit* outDirEdit_ = nullptr;
    QLabel* resLabel_ = nullptr;
    QComboBox* resCombo_ = nullptr;
    QComboBox* msaaCombo_ = nullptr;
    QCheckBox* fullscreenCheck_ = nullptr;
    QLineEdit* compilingTextEdit_ = nullptr;
    QLineEdit* loadingTextEdit_ = nullptr;
    QPushButton* bgColorBtn_ = nullptr;
    QPushButton* accentColorBtn_ = nullptr;
    QLineEdit* bgImageEdit_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* exportBtn_ = nullptr;
    QPushButton* openFolderBtn_ = nullptr;
    QTimer busyTimer_;
    std::chrono::steady_clock::time_point exportStart_{};
    std::thread exportThread_;
    bool exporting_ = false;
};

} // namespace Pi
