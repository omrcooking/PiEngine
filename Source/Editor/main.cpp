#include "Core/CrashReporter.hpp"
#include "Core/DX12Renderer.hpp"
#include "Editor/BlueprintEditorDialog.hpp"
#include "Editor/ExportGameDialog.hpp"
#include "Editor/MainWindow.hpp"
#include "Editor/ProjectLauncherDialog.hpp"
#include "Editor/ProjectManager.hpp"
#include "Editor/ScriptEditorDialog.hpp"
#include "Editor/SplashScreen.hpp"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QStringList>
#include <QTimer>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("Pi Engine");
    app.setOrganizationName("Pi Engine");
    app.setStyle("Fusion");
    {
        const QStringList iconCandidates{
            QCoreApplication::applicationDirPath() + "/Resources/pi_logo.ico",
            QDir::currentPath() + "/Source/Editor/Resources/pi_logo.ico",
            QCoreApplication::applicationDirPath() + "/Resources/pi_logo.png"
        };
        for (const QString& p : iconCandidates) {
            QIcon ic(p);
            if (!ic.isNull()) { app.setWindowIcon(ic); break; }
        }
    }

    QFont uiFont("Segoe UI");
    uiFont.setPointSize(9);
    uiFont.setWeight(QFont::Normal);
    uiFont.setHintingPreference(QFont::PreferFullHinting);
    uiFont.setStyleStrategy(QFont::PreferAntialias);
    app.setFont(uiFont);

    QString directScenePath;
    QString directProjectPath;
    QString screenshotLauncherPath;
    QString screenshotLauncherNewPath;
    QString screenshotScriptFile;
    QString screenshotScriptOut;
    QString exportScenePath;
    QString exportOutDir;
    QString exportGameName;
    QString shotExportScenePath;
    QString shotExportOutPng;
    QString shotBpPath;
    QString shotBpOutPng;
    QString shotMainScenePath;
    QString shotMainOutPng;
    Pi::GraphicsBackend initialBackend = Pi::GraphicsBackend::DX12;
    bool testCrash = false;
    bool noCrashHandler = false;

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString& a = args[i];
        if (a == "--screenshot-launcher" && i + 1 < args.size()) {
            screenshotLauncherPath = args[++i];
        } else if (a == "--screenshot-launcher-new" && i + 1 < args.size()) {
            screenshotLauncherNewPath = args[++i];
        } else if (a == "--screenshot-script" && i + 2 < args.size()) {
            screenshotScriptFile = args[++i];
            screenshotScriptOut = args[++i];
        } else if (a == "--screenshot-export-dialog" && i + 2 < args.size()) {
            shotExportScenePath = args[++i];
            shotExportOutPng = args[++i];
        } else if (a == "--screenshot-blueprint" && i + 2 < args.size()) {
            shotBpPath = args[++i];
            shotBpOutPng = args[++i];
        } else if (a == "--screenshot-main" && i + 2 < args.size()) {
            shotMainScenePath = args[++i];
            shotMainOutPng = args[++i];
        } else if (a == "--export-test" && i + 3 < args.size()) {
            exportScenePath = args[++i];
            exportOutDir = args[++i];
            exportGameName = args[++i];
        } else if (a == "--test-crash") {
            testCrash = true;
        } else if (a == "--no-crash-handler") {
            noCrashHandler = true;
        } else if (a == "--backend" && i + 1 < args.size()) {
            initialBackend = Pi::ParseGraphicsBackend(args[++i].toStdString(), Pi::GraphicsBackend::DX12);
        } else if (a == "--project" && i + 1 < args.size()) {
            directProjectPath = args[++i];
        } else if (a == "--scene" && i + 1 < args.size()) {
            directScenePath = args[++i];
        } else if (!a.startsWith("--") && directScenePath.isEmpty() && directProjectPath.isEmpty()) {
            if (a.endsWith(".piproj", Qt::CaseInsensitive)) directProjectPath = a;
            else directScenePath = a;
        }
    }

    const bool automatedMode =
        !exportScenePath.isEmpty() ||
        !shotExportScenePath.isEmpty() ||
        !shotBpOutPng.isEmpty() ||
        !shotMainOutPng.isEmpty() ||
        !screenshotScriptFile.isEmpty() ||
        !screenshotLauncherPath.isEmpty() ||
        !screenshotLauncherNewPath.isEmpty();

    struct CrashReporterScope {
        ~CrashReporterScope() { Pi::CrashReporter::Shutdown(); }
    } crashScope;
    Pi::CrashReporter::Install({"Pi Engine", !automatedMode && !noCrashHandler});

    if (testCrash) {
        Pi::CrashReporter::TriggerTestCrash();
        return 0;
    }

    if (!exportScenePath.isEmpty() && !exportOutDir.isEmpty() && !exportGameName.isEmpty()) {
        Pi::ExportConfig cfg;
        cfg.gameTitle = exportGameName;
        cfg.outputDir = exportOutDir;
        cfg.startupScenePath = exportScenePath;
        QString exePath, err;
        if (!Pi::ExportStandaloneGame(cfg, exePath, err)) {
            return 1;
        }
        return 0;
    }

    if (!shotExportScenePath.isEmpty() && !shotExportOutPng.isEmpty()) {
        Pi::ExportGameDialog dlg(QFileInfo(shotExportScenePath).completeBaseName(), shotExportScenePath, QString(), nullptr);
        dlg.show();
        app.processEvents();
        QTimer::singleShot(250, &dlg, [&dlg, &shotExportOutPng, &app]() {
            dlg.grab().save(shotExportOutPng);
            dlg.close();
            app.quit();
        });
        return app.exec();
    }

    if (!shotBpOutPng.isEmpty()) {
        Pi::BlueprintEditorDialog bp(shotBpPath, nullptr);
        bp.show();
        bp.FrameAllNodes();
        app.processEvents();
        QTimer::singleShot(350, &bp, [&bp, &shotBpOutPng, &app]() {
            bp.FrameAllNodes();
            bp.grab().save(shotBpOutPng);
            bp.close();
            app.quit();
        });
        return app.exec();
    }

    auto setProjectShaderCache = [](const QString& rootDir) {
        if (rootDir.isEmpty()) return;
        const QString cacheDir = QDir::cleanPath(QDir(rootDir).filePath("Compiled/ShaderCache"));
        Pi::DX12Renderer::SetShaderCacheDir(cacheDir.toStdString());
    };
    auto inferProjectRootFromScene = [](const QString& scenePath) -> QString {
        if (scenePath.isEmpty()) return {};
        QDir dir = QFileInfo(scenePath).dir();
        if (dir.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) dir.cdUp();
        return dir.absolutePath();
    };

    if (!shotMainOutPng.isEmpty()) {
        if (!shotMainScenePath.isEmpty()) {
            setProjectShaderCache(inferProjectRootFromScene(shotMainScenePath));
        }
        Pi::MainWindow window(nullptr);
        if (!shotMainScenePath.isEmpty()) {
            window.OpenScenePath(shotMainScenePath.toStdString());
        }
        window.resize(1360, 820);
        window.show();
        app.processEvents();
        QTimer::singleShot(800, &window, [&window, &shotMainOutPng, &app]() {
            window.grab().save(shotMainOutPng);
            window.close();
            app.quit();
        });
        return app.exec();
    }

    if (!screenshotScriptFile.isEmpty() && !screenshotScriptOut.isEmpty()) {
        auto* editor = new Pi::ScriptEditorDialog(nullptr, 0, "PiEntity", screenshotScriptFile.toStdString(), nullptr);
        editor->showMaximized();
        app.processEvents();
        QTimer::singleShot(350, editor, [editor, &screenshotScriptOut, &app]() {
            editor->grab().save(screenshotScriptOut);
            editor->close();
            app.quit();
        });
        return app.exec();
    }

    if (!screenshotLauncherPath.isEmpty() || !screenshotLauncherNewPath.isEmpty()) {
        Pi::ProjectLauncherDialog launcher;
        if (!screenshotLauncherNewPath.isEmpty()) {
            launcher.ShowNewProjectTab();
        }
        launcher.show();
        app.processEvents();
        const QString outPath = !screenshotLauncherPath.isEmpty() ? screenshotLauncherPath : screenshotLauncherNewPath;
        QTimer::singleShot(300, &launcher, [&launcher, outPath, &app]() {
            launcher.grab().save(outPath);
            app.quit();
        });
        return app.exec();
    }

    // Direct open (--project / --scene / file association) bypasses launcher
    if (!directProjectPath.isEmpty() || !directScenePath.isEmpty()) {
        Pi::ProjectInfo directInfo;
        bool hasDirectProject = false;
        if (!directProjectPath.isEmpty()) {
            QString err;
            hasDirectProject = Pi::ProjectManager::LoadProjectManifest(directProjectPath, directInfo, err);
            if (hasDirectProject) {
                setProjectShaderCache(directInfo.rootDir);
            }
        } else if (!directScenePath.isEmpty()) {
            setProjectShaderCache(inferProjectRootFromScene(directScenePath));
        }

        Pi::SplashScreen splash;
        splash.show();
        splash.SetProgress(5, "Starting Pi Engine...");

        Pi::MainWindow window(&splash, nullptr, initialBackend);
        if (hasDirectProject) {
            window.OpenProject(directInfo);
        } else if (!directScenePath.isEmpty()) {
            window.OpenScenePath(directScenePath.toStdString());
        }
        splash.SetProgress(100, "Ready.");
        window.show();
        splash.close();
        return app.exec();
    }

    // Default startup: ALWAYS show Project Launcher first so projects are created/selected before editor launches.
    while (true) {
        Pi::ProjectLauncherDialog launcher;
        if (launcher.exec() != QDialog::Accepted) {
            return 0;
        }
        const Pi::ProjectInfo project = launcher.SelectedProject();
        setProjectShaderCache(project.rootDir);

        Pi::SplashScreen splash;
        splash.show();
        splash.SetProgress(5, QString("Opening %1...").arg(project.name));

        Pi::MainWindow window(&splash, nullptr, initialBackend);
        window.OpenProject(project);
        splash.SetProgress(100, "Ready.");
        window.show();
        splash.close();

        const int code = app.exec();
        if (!window.WantsReturnToLauncher()) {
            return code;
        }
    }
}
