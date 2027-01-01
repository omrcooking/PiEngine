#include "Editor/ExportGameDialog.hpp"

#include "Core/Mesh.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/PakVfs.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>
#include <unordered_map>

namespace Pi {

namespace {

QString SanitizeExeName(const QString& raw) {
    QString s = raw.trimmed();
    s.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
    s.replace(' ', '_');
    while (s.endsWith('.') || s.endsWith('_')) s.chop(1);
    return s.isEmpty() ? QString("PiGame") : s;
}

bool CopyDirRecursive(const QString& srcDir, const QString& dstDir) {
    QDir src(srcDir);
    if (!src.exists()) return false;
    QDir().mkpath(dstDir);
    QDirIterator it(srcDir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = src.relativeFilePath(fi.absoluteFilePath());
        const QString target = QDir(dstDir).filePath(rel);
        if (fi.isDir()) {
            QDir().mkpath(target);
        } else {
            QDir().mkpath(QFileInfo(target).absolutePath());
            if (QFile::exists(target)) QFile::remove(target);
            QFile::copy(fi.absoluteFilePath(), target);
        }
    }
    return true;
}

void RewritePortableScriptPaths(const QString& scriptsDir, const QString& projectRootNorm, const QString& projectDirName) {
    if (!QDir(scriptsDir).exists()) return;
    QDirIterator it(scriptsDir, QStringList{"*.lua", "*.muss"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        QTextStream in(&f);
        in.setEncoding(QStringConverter::Utf8);
        QString txt = in.readAll();
        f.close();

        const QString orig = txt;
        if (!projectRootNorm.isEmpty()) {
            QString withSlash = projectRootNorm;
            if (!withSlash.endsWith('/')) withSlash += '/';
            QString withBack = withSlash;
            withBack.replace('/', '\\');
            txt.replace(withSlash, "Data/", Qt::CaseInsensitive);
            txt.replace(withBack, "Data/", Qt::CaseInsensitive);
        }
        if (!projectDirName.isEmpty()) {
            txt.replace("Projects/" + projectDirName + "/", "Data/", Qt::CaseInsensitive);
            txt.replace("Projects\\" + projectDirName + "\\", "Data/", Qt::CaseInsensitive);
        }

        if (txt != orig) {
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
                QTextStream out(&f);
                out.setEncoding(QStringConverter::Utf8);
                out << txt;
            }
        }
    }
}

} // namespace

QString FindEngineRootDir(const QString& appDir) {
    QDir d(appDir);
    if (d.exists("Platform/Android")) return QDir::cleanPath(d.absolutePath());
    if (d.cdUp() && d.exists("Platform/Android")) return QDir::cleanPath(d.absolutePath());
    return QDir::cleanPath(appDir);
}

void SubstituteTokensInDir(const QString& dirPath, const QList<QPair<QString, QString>>& pairs) {
    QDirIterator it(dirPath, QStringList{"*.kts", "*.gradle", "*.xml", "*.java", "*.plist", "*.desktop", "*.in", "*.sh", "*.txt"},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString p = it.next();
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        QString txt = QString::fromUtf8(f.readAll());
        f.close();
        const QString orig = txt;
        for (const auto& [k, v] : pairs) {
            txt.replace(k, v);
        }
        if (txt != orig && f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            f.write(txt.toUtf8());
            f.close();
        }
    }
}

bool ExportStandaloneGame(const ExportConfig& cfg, QString& outExePath, QString& outError) {
    if (cfg.startupScenePath.isEmpty() || !QFileInfo::exists(cfg.startupScenePath)) {
        outError = "Save the scene first or select a valid .piscene file.";
        return false;
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    const QString engineRoot = FindEngineRootDir(appDir);
    const QString runtimeSrc = QDir(appDir).filePath("PiRuntime.exe");
    if (cfg.targetPlatform == ExportTargetPlatform::Windows && !QFileInfo::exists(runtimeSrc)) {
        outError = "PiRuntime.exe template not found beside PiEngine.exe: " + runtimeSrc;
        return false;
    }

    const QString safeName = SanitizeExeName(cfg.gameTitle);
    const QString outBaseName = (cfg.targetPlatform == ExportTargetPlatform::Windows) ? safeName
                              : (cfg.targetPlatform == ExportTargetPlatform::Android) ? (safeName + "_Android")
                              : (cfg.targetPlatform == ExportTargetPlatform::Linux)   ? (safeName + "_Linux")
                              : (safeName + "_macOS");
    const QString outRoot = QDir::cleanPath(QDir(cfg.outputDir).filePath(outBaseName));
    const QString stageRoot = QDir(outRoot).filePath(".pi_pak_stage");
    QDir(stageRoot).removeRecursively();

    const QString dataDir = QDir(stageRoot).filePath("Data");
    const QString scenesDst = QDir(dataDir).filePath("Scenes");
    const QString assetsDst = QDir(dataDir).filePath("Assets");
    const QString scriptsDst = QDir(dataDir).filePath("Scripts");
    const QString blueprintsDst = QDir(dataDir).filePath("Blueprints");
    const QString prefabsDst = QDir(dataDir).filePath("Prefabs");
    const QString animationsDst = QDir(dataDir).filePath("Animations");
    const QString materialsDst = QDir(dataDir).filePath("Materials");

    QDir().mkpath(scenesDst);
    QDir().mkpath(assetsDst);
    QDir().mkpath(scriptsDst);
    QDir().mkpath(blueprintsDst);
    QDir().mkpath(prefabsDst);
    QDir().mkpath(animationsDst);
    QDir().mkpath(materialsDst);

    // 1. Copy standalone Windows native runtime binary & DLLs only when targeting Windows
    const QString exeDst = QDir(outRoot).filePath(safeName + ".exe");
    if (cfg.targetPlatform == ExportTargetPlatform::Windows) {
        if (QFile::exists(exeDst)) QFile::remove(exeDst);
        if (!QFile::copy(runtimeSrc, exeDst)) {
            outError = "Failed to copy PiRuntime.exe to: " + exeDst;
            return false;
        }
        for (const QString& dllName : QStringList{"pi_muss_ffi.dll", "nvngx_dlss.dll", "PiCrashHandler.exe"}) {
            const QString src = QDir(appDir).filePath(dllName);
            if (QFileInfo::exists(src)) {
                const QString dst = QDir(outRoot).filePath(dllName);
                if (QFile::exists(dst)) QFile::remove(dst);
                QFile::copy(src, dst);
            }
        }
    }
    const QString mussLibSrc = QDir(appDir).filePath("MussLib");
    if (QDir(mussLibSrc).exists()) {
        CopyDirRecursive(mussLibSrc, QDir(stageRoot).filePath("MussLib"));
    }
    const QString interFontSrc = QDir(appDir).filePath("Resources/Inter.ttf");
    if (QFileInfo::exists(interFontSrc)) {
        const QString resDstDir = QDir(stageRoot).filePath("Resources");
        QDir().mkpath(resDstDir);
        const QString fontDst = QDir(resDstDir).filePath("Inter.ttf");
        if (QFile::exists(fontDst)) QFile::remove(fontDst);
        QFile::copy(interFontSrc, fontDst);
    }

    // 2. Determine project root (either explicit or inferred from scene file location)
    QString projRoot = QDir::cleanPath(QDir::fromNativeSeparators(cfg.projectRootDir));
    if (projRoot.isEmpty()) {
        const QFileInfo sfi(cfg.startupScenePath);
        const QDir sd = sfi.dir();
        if (sd.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) {
            QDir parent = sd;
            parent.cdUp();
            projRoot = QDir::cleanPath(parent.absolutePath());
        } else {
            projRoot = QDir::cleanPath(sd.absolutePath());
        }
    }
    const QString projDirName = QFileInfo(projRoot).fileName();

    // Copy entire project Assets/ & Scripts/ folders so dynamic runtime files (dofile, meshes, masks) are always included.
    if (QDir(QDir(projRoot).filePath("Assets")).exists()) {
        CopyDirRecursive(QDir(projRoot).filePath("Assets"), assetsDst);
    }
    if (QDir(QDir(projRoot).filePath("Scripts")).exists()) {
        CopyDirRecursive(QDir(projRoot).filePath("Scripts"), scriptsDst);
    }
    if (QDir(QDir(projRoot).filePath("Blueprints")).exists()) {
        CopyDirRecursive(QDir(projRoot).filePath("Blueprints"), blueprintsDst);
    }
    if (QDir(QDir(projRoot).filePath("Prefabs")).exists()) {
        CopyDirRecursive(QDir(projRoot).filePath("Prefabs"), prefabsDst);
    }
    if (QDir(QDir(projRoot).filePath("Animations")).exists()) {
        CopyDirRecursive(QDir(projRoot).filePath("Animations"), animationsDst);
    }
    if (QDir(QDir(projRoot).filePath("Materials")).exists()) {
        CopyDirRecursive(QDir(projRoot).filePath("Materials"), materialsDst);
    }

    // 3. Collect ALL project .piscene files (+ explicit startupScenePath) so multi-scene games work in game.pak
    QStringList sceneFiles;
    auto addSceneFile = [&](const QString& p) {
        const QString clean = QDir::cleanPath(p);
        if (QFileInfo::exists(clean) && !sceneFiles.contains(clean, Qt::CaseInsensitive)) {
            sceneFiles.push_back(clean);
        }
    };
    addSceneFile(cfg.startupScenePath);
    for (const QString& searchDir : {projRoot, QDir(projRoot).filePath("Scenes")}) {
        if (!QDir(searchDir).exists()) continue;
        QDirIterator scIt(searchDir, QStringList{"*.piscene"}, QDir::Files);
        while (scIt.hasNext()) {
            addSceneFile(scIt.next());
        }
    }

    std::unordered_map<std::string, std::string> copiedCache;
    auto remapPathForScene = [&](std::string& field, const QString& scenePath, const QString& subFolder, const QString& dstBaseDir) {
        if (field.empty()) return;
        QString suffix;
        QString rawField = QString::fromStdString(field);
        const int matIdxPos = rawField.lastIndexOf("#mat=");
        if (matIdxPos > 0) {
            suffix = rawField.mid(matIdxPos);
            rawField = rawField.left(matIdxPos);
        }
        const QString orig = QDir::cleanPath(QDir::fromNativeSeparators(rawField));
        if (orig.startsWith("Data/", Qt::CaseInsensitive)) return;

        if (auto it = copiedCache.find(orig.toLower().toStdString()); it != copiedCache.end()) {
            field = it->second + suffix.toStdString();
            return;
        }

        // Resolve absolute or relative path
        QString srcAbs = orig;
        if (QFileInfo(orig).isRelative()) {
            const QString tryProj = QDir(projRoot).filePath(orig);
            const QString tryScene = QFileInfo(scenePath).dir().filePath(orig);
            if (QFileInfo::exists(tryProj)) srcAbs = tryProj;
            else if (QFileInfo::exists(tryScene)) srcAbs = tryScene;
        }

        if (!QFileInfo::exists(srcAbs)) return;

        QString relName;
        const QString subRoot = QDir::cleanPath(QDir(projRoot).filePath(subFolder));
        if (srcAbs.startsWith(subRoot + "/", Qt::CaseInsensitive)) {
            relName = QDir(subRoot).relativeFilePath(srcAbs);
        } else {
            relName = QFileInfo(srcAbs).fileName();
        }
        const QString dstFile = QDir(dstBaseDir).filePath(relName);
        QDir().mkpath(QFileInfo(dstFile).absolutePath());
        if (!QFileInfo::exists(dstFile)) {
            QFile::copy(srcAbs, dstFile);
        }
        const std::string portable = ("Data/" + subFolder + "/" + QDir::fromNativeSeparators(relName)).toStdString();
        copiedCache[orig.toLower().toStdString()] = portable;
        field = portable + suffix.toStdString();
    };

    for (const QString& scPath : sceneFiles) {
        Scene scene;
        std::string loadErr;
        if (!SceneSerializer::LoadFromFile(scene, scPath.toStdString(), loadErr)) {
            if (QDir::cleanPath(scPath).compare(QDir::cleanPath(cfg.startupScenePath), Qt::CaseInsensitive) == 0) {
                QDir(stageRoot).removeRecursively();
                outError = QString::fromStdString(loadErr);
                return false;
            }
            continue;
        }
        for (Entity& e : scene.EntitiesMutable()) {
            remapPathForScene(e.meshPath, scPath, "Assets", assetsDst);
            remapPathForScene(e.material.texturePath, scPath, "Assets", assetsDst);
            remapPathForScene(e.material.normalMapPath, scPath, "Assets", assetsDst);
            remapPathForScene(e.material.roughnessMapPath, scPath, "Assets", assetsDst);
            remapPathForScene(e.material.aoMapPath, scPath, "Assets", assetsDst);
            remapPathForScene(e.audio.clipPath, scPath, "Assets", assetsDst);
            remapPathForScene(e.animation.clipPath, scPath, "Animations", animationsDst);
            remapPathForScene(e.material.materialAssetPath, scPath, "Materials", materialsDst);
            if (QString::fromStdString(e.script.scriptPath).endsWith(".piblueprint", Qt::CaseInsensitive)) {
                remapPathForScene(e.script.scriptPath, scPath, "Blueprints", blueprintsDst);
            } else {
                remapPathForScene(e.script.scriptPath, scPath, "Scripts", scriptsDst);
            }
        }
        if (!scene.Lighting().grassHeightmapPath.empty()) {
            remapPathForScene(scene.Lighting().grassHeightmapPath, scPath, "Assets", assetsDst);
        }
        const QString outScFile = QDir(scenesDst).filePath(QFileInfo(scPath).fileName());
        std::string saveErr;
        if (!SceneSerializer::SaveToFile(scene, outScFile.toStdString(), saveErr)) {
            QDir(stageRoot).removeRecursively();
            outError = QString::fromStdString(saveErr);
            return false;
        }
    }

    // Rewrite workspace-absolute or Projects/<Name>/ prefixes inside exported scripts to portable Data/
    RewritePortableScriptPaths(scriptsDst, projRoot, projDirName);

    // Optional custom loading screen background PNG
    QString portableLoadingBg;
    if (!cfg.loadingBgImagePath.isEmpty() && QFileInfo::exists(cfg.loadingBgImagePath)) {
        const QString bgDst = QDir(assetsDst).filePath("loading_bg.png");
        if (QFile::exists(bgDst)) QFile::remove(bgDst);
        if (QFile::copy(cfg.loadingBgImagePath, bgDst)) {
            portableLoadingBg = "Data/Assets/loading_bg.png";
        }
    }

    const QString sceneFileName = QFileInfo(cfg.startupScenePath).fileName();

    // 4. Write portable game.json manifest into staging tree (encrypted inside game.pak!)
    QJsonObject manifest;
    manifest["title"] = cfg.gameTitle.trimmed().isEmpty() ? safeName : cfg.gameTitle.trimmed();
    manifest["startupScene"] = "Data/Scenes/" + sceneFileName;
    manifest["width"] = static_cast<int>(cfg.width);
    manifest["height"] = static_cast<int>(cfg.height);
    manifest["fullscreen"] = cfg.fullscreen;
    manifest["msaa"] = static_cast<int>(cfg.msaaSamples);
    manifest["compilingText"] = cfg.compilingText.trimmed().isEmpty() ? QString("Compiling Shaders...") : cfg.compilingText.trimmed();
    manifest["loadingText"] = cfg.loadingText.trimmed().isEmpty() ? QString("Loading Shaders...") : cfg.loadingText.trimmed();
    manifest["loadingBgColor"] = cfg.loadingBgColor.trimmed().isEmpty() ? QString("#0B0E15") : cfg.loadingBgColor.trimmed();
    manifest["loadingAccentColor"] = cfg.loadingAccentColor.trimmed().isEmpty() ? QString("#3975d6") : cfg.loadingAccentColor.trimmed();
    if (!portableLoadingBg.isEmpty()) {
        manifest["loadingBgImage"] = portableLoadingBg;
    }

    QFile jf(QDir(stageRoot).filePath("game.json"));
    if (!jf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QDir(stageRoot).removeRecursively();
        outError = "Failed to write game.json.";
        return false;
    }
    jf.write(QJsonDocument(manifest).toJson(QJsonDocument::Indented));
    jf.close();

    // 5. Pack & AES-256-GCM encrypt EVERY staged asset/script/scene/font/manifest into game.pak
    std::vector<PakSourceItem> pakItems;
    QDir stageDir(stageRoot);
    QDirIterator sit(stageRoot, QDir::Files, QDirIterator::Subdirectories);
    while (sit.hasNext()) {
        const QString absFile = sit.next();
        const QString relPath = QDir::fromNativeSeparators(stageDir.relativeFilePath(absFile));
        PakSourceItem item;
        item.virtualPath = relPath.toStdString();
        item.diskPath = absFile.toStdString();
        pakItems.push_back(std::move(item));
    }

    const QString pakDst = QDir(outRoot).filePath("game.pak");
    if (QFile::exists(pakDst)) QFile::remove(pakDst);
    std::string pakErr;
    if (!PakVfs::WriteEncryptedPak(pakItems, pakDst.toStdString(), pakErr, 6)) {
        QDir(stageRoot).removeRecursively();
        outError = "Failed to encrypt game.pak: " + QString::fromStdString(pakErr);
        return false;
    }

    // Remove staging dir & any stale loose Data/MussLib/Resources/game.json folders from output root
    QDir(stageRoot).removeRecursively();
    QDir(QDir(outRoot).filePath("Data")).removeRecursively();
    QDir(QDir(outRoot).filePath("MussLib")).removeRecursively();
    QDir(QDir(outRoot).filePath("Resources")).removeRecursively();
    QFile::remove(QDir(outRoot).filePath("game.json"));

    const QString appDisplay = cfg.gameTitle.trimmed().isEmpty() ? safeName : cfg.gameTitle.trimmed();

    if (cfg.targetPlatform == ExportTargetPlatform::Windows) {
        outExePath = exeDst;
        return true;
    }

    if (cfg.targetPlatform == ExportTargetPlatform::Android) {
        const QString tplDir = QDir(engineRoot).filePath("Platform/Android");
        if (!QDir(tplDir).exists()) {
            outError = "Android template directory missing: " + tplDir;
            return false;
        }
        CopyDirRecursive(tplDir, outRoot);
        const QString pkgId = cfg.androidPackageId.trimmed().isEmpty() ? QString("com.piengine.game") : cfg.androidPackageId.trimmed();

        // Auto-detect Android SDK, NDK, Java (JDK), and Gradle (including Pi Works Launcher module installs)
        const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
        const QString piModulesDir = localAppData.isEmpty() ? QString() : QDir(localAppData).filePath("PiWorks/Modules");

        auto firstExistingDir = [](const QStringList& cands) -> QString {
            for (const QString& c : cands) {
                if (!c.isEmpty() && QDir(c).exists()) return QDir::cleanPath(c);
            }
            return QString();
        };
        auto firstExistingFile = [](const QStringList& cands) -> QString {
            for (const QString& c : cands) {
                if (!c.isEmpty() && QFileInfo::exists(c)) return QDir::cleanPath(c);
            }
            return QString();
        };

        const QString sdkHome = firstExistingDir({
            qEnvironmentVariable("ANDROID_HOME"),
            qEnvironmentVariable("ANDROID_SDK_ROOT"),
            localAppData.isEmpty() ? QString() : QDir(localAppData).filePath("Android/Sdk")
        });

        QStringList ndkCandidates{
            qEnvironmentVariable("ANDROID_NDK_HOME"),
            qEnvironmentVariable("ANDROID_NDK_ROOT")
        };
        if (!piModulesDir.isEmpty()) {
            const QDir ndkMod(QDir(piModulesDir).filePath("android-ndk"));
            if (ndkMod.exists()) {
                for (const QString& sub : ndkMod.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed)) {
                    ndkCandidates << ndkMod.filePath(sub);
                }
            }
        }
        if (!sdkHome.isEmpty()) {
            const QDir sdkNdk(QDir(sdkHome).filePath("ndk"));
            if (sdkNdk.exists()) {
                for (const QString& sub : sdkNdk.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed)) {
                    ndkCandidates << sdkNdk.filePath(sub);
                }
            }
        }
        const QString ndkHome = firstExistingDir(ndkCandidates);

        // Read actual NDK Pkg.Revision from <ndkHome>/source.properties so AGP never fails with CXX1104 mismatch
        QString ndkVersion = "27.2.12479018";
        if (!ndkHome.isEmpty()) {
            QFile sp(QDir(ndkHome).filePath("source.properties"));
            if (sp.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString text = QString::fromUtf8(sp.readAll());
                const QRegularExpression re(R"(Pkg\.Revision\s*=\s*([^\r\n]+))");
                const auto m = re.match(text);
                if (m.hasMatch()) ndkVersion = m.captured(1).trimmed();
            }
        }

        SubstituteTokensInDir(outRoot, {
            {"{{APP_NAME}}", appDisplay},
            {"{{PACKAGE_ID}}", pkgId},
            {"{{ENGINE_ROOT}}", QDir::fromNativeSeparators(engineRoot)},
            {"{{NDK_PATH}}", QDir::fromNativeSeparators(ndkHome)},
            {"{{NDK_VERSION}}", ndkVersion}
        });

        // Embed AES-256-GCM encrypted game.pak directly into Android APK assets/
        const QString apkAssetsDir = QDir(outRoot).filePath("app/src/main/assets");
        QDir().mkpath(apkAssetsDir);
        const QString apkPak = QDir(apkAssetsDir).filePath("game.pak");
        if (QFile::exists(apkPak)) QFile::remove(apkPak);
        QFile::rename(pakDst, apkPak);

        // Export real meshes (.pimesh), albedo textures (.pitex), and full PBR lighting snapshot (startup_scene.txt)
        // so Android GLES3 renders with full visual parity against the PC DX12 renderer.
        {
            Scene androidScene;
            std::string loadErr;
            if (SceneSerializer::LoadFromFile(androidScene, cfg.startupScenePath.toStdString(), loadErr)) {
                const QString meshOutDir = QDir(apkAssetsDir).filePath("meshes");
                const QString texOutDir = QDir(apkAssetsDir).filePath("textures");
                QDir().mkpath(meshOutDir);
                QDir().mkpath(texOutDir);

                auto resolveAssetFile = [&](const std::string& rawPath) -> QString {
                    if (rawPath.empty()) return QString();
                    const QString q = QString::fromStdString(rawPath);
                    const QString cleanQ = QDir::cleanPath(QDir::fromNativeSeparators(q));
                    if (QFileInfo(cleanQ).isAbsolute() && QFileInfo::exists(cleanQ)) return cleanQ;
                    for (const QString& base : {projRoot, stageRoot, QDir(stageRoot).filePath("Data"), engineRoot}) {
                        if (base.isEmpty()) continue;
                        const QString cand = QDir::cleanPath(QDir(base).filePath(cleanQ));
                        if (QFileInfo::exists(cand)) return cand;
                    }
                    return QString();
                };

                auto writePiMesh = [&](const QString& outPath, const MeshData& md) {
                    QFile mf(outPath);
                    if (!mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
                    const uint32_t vc = static_cast<uint32_t>(md.vertices.size());
                    const uint32_t ic = static_cast<uint32_t>(md.indices.size());
                    mf.write(reinterpret_cast<const char*>(&vc), sizeof(uint32_t));
                    mf.write(reinterpret_cast<const char*>(&ic), sizeof(uint32_t));
                    for (const auto& v : md.vertices) {
                        const float rec[8]{
                            v.position[0], v.position[1], v.position[2],
                            v.normal[0], v.normal[1], v.normal[2],
                            v.uv[0], v.uv[1]
                        };
                        mf.write(reinterpret_cast<const char*>(rec), sizeof(rec));
                    }
                    if (ic > 0) {
                        mf.write(reinterpret_cast<const char*>(md.indices.data()), static_cast<qint64>(ic * sizeof(uint32_t)));
                    }
                    mf.close();
                };

                std::unordered_map<std::string, int> meshMap;
                int nextMeshIdx = 0;
                auto getOrExportMesh = [&](const Entity& e) -> int {
                    const bool isCustom = (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty());
                    const std::string key = isCustom
                        ? ("file:" + e.meshPath)
                        : ("prim:" + std::to_string(static_cast<int>(e.primitive)));
                    if (auto it = meshMap.find(key); it != meshMap.end()) return it->second;

                    MeshData data;
                    bool loaded = false;
                    if (isCustom) {
                        const QString resolved = resolveAssetFile(e.meshPath);
                        if (!resolved.isEmpty()) {
                            std::string mErr;
                            if (auto cached = ModelLoader::LoadCached(resolved.toStdString(), mErr); cached && !cached->vertices.empty()) {
                                data = *cached;
                                loaded = true;
                            }
                        }
                    }
                    if (!loaded) {
                        data = MeshGenerator::CreatePrimitive(isCustom ? PrimitiveType::Cube : e.primitive);
                        if (data.vertices.empty()) data = MeshGenerator::CreateCube();
                    }

                    const int idx = nextMeshIdx++;
                    writePiMesh(QDir(meshOutDir).filePath(QString("m%1.pimesh").arg(idx)), data);
                    meshMap.emplace(key, idx);
                    return idx;
                };

                std::unordered_map<std::string, int> texMap;
                int nextTexIdx = 0;
                auto getOrExportTex = [&](const std::string& rawPath) -> int {
                    if (rawPath.empty()) return -1;
                    if (auto it = texMap.find(rawPath); it != texMap.end()) return it->second;
                    const QString resolved = resolveAssetFile(rawPath);
                    if (resolved.isEmpty()) {
                        texMap.emplace(rawPath, -1);
                        return -1;
                    }
                    QImage img(resolved);
                    if (img.isNull()) {
                        texMap.emplace(rawPath, -1);
                        return -1;
                    }
                    if (img.width() > 1024 || img.height() > 1024) {
                        img = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    }
                    img = img.convertToFormat(QImage::Format_RGBA8888);
                    const uint32_t w = static_cast<uint32_t>(img.width());
                    const uint32_t h = static_cast<uint32_t>(img.height());
                    const int idx = nextTexIdx++;
                    QFile tf(QDir(texOutDir).filePath(QString("t%1.pitex").arg(idx)));
                    if (tf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        tf.write(reinterpret_cast<const char*>(&w), sizeof(uint32_t));
                        tf.write(reinterpret_cast<const char*>(&h), sizeof(uint32_t));
                        for (uint32_t y = 0; y < h; ++y) {
                            tf.write(reinterpret_cast<const char*>(img.constScanLine(static_cast<int>(y))), static_cast<qint64>(w * 4u));
                        }
                        tf.close();
                    }
                    texMap.emplace(rawPath, idx);
                    return idx;
                };

                QFile sf(QDir(apkAssetsDir).filePath("startup_scene.txt"));
                if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
                    QTextStream ts(&sf);
                    ts.setRealNumberPrecision(5);
                    const LightingSettings& L = androidScene.Lighting();
                    ts << "S "
                       << L.sunAzimuthDeg << ' ' << L.sunElevationDeg << ' '
                       << L.sunColor[0] << ' ' << L.sunColor[1] << ' ' << L.sunColor[2] << ' '
                       << L.sunIntensity << ' ' << L.ambientIntensity << ' '
                       << L.backgroundColor[0] << ' ' << L.backgroundColor[1] << ' ' << L.backgroundColor[2] << ' '
                       << L.exposure << ' ' << L.fogDensity << ' '
                       << (L.shadowsEnabled ? 1 : 0) << ' ' << L.shadowStrength << ' '
                       << (L.acesEnabled ? 1 : 0) << ' '
                       << (L.skyEnabled ? 1 : 0) << ' '
                       << (L.cloudsEnabled ? 1 : 0) << ' '
                       << L.cloudCoverage << ' ' << L.cloudDensity << '\n';

                    bool wroteCam = false;
                    int pointLightCount = 0;
                    for (const auto& e : androidScene.Entities()) {
                        if (!wroteCam && e.camera.enabled) {
                            const TransformComponent wt = androidScene.ComputeWorldTransform(e.id);
                            float tx = 0.0f, ty = 0.5f, tz = 0.0f;
                            if (!e.camera.targetEntityName.empty()) {
                                if (const Entity* tgt = androidScene.FindEntityByName(e.camera.targetEntityName)) {
                                    const TransformComponent tw = androidScene.ComputeWorldTransform(tgt->id);
                                    tx = tw.position[0] + e.camera.lookAtOffset[0];
                                    ty = tw.position[1] + e.camera.lookAtOffset[1];
                                    tz = tw.position[2] + e.camera.lookAtOffset[2];
                                }
                            } else {
                                constexpr float kDeg2Rad = 3.14159265f / 180.0f;
                                const float yaw = wt.rotationDeg[1] * kDeg2Rad;
                                const float pitch = wt.rotationDeg[0] * kDeg2Rad;
                                const float fx = std::sin(yaw) * std::cos(pitch);
                                const float fy = -std::sin(pitch);
                                const float fz = std::cos(yaw) * std::cos(pitch);
                                tx = wt.position[0] + fx * 6.0f;
                                ty = wt.position[1] + fy * 6.0f;
                                tz = wt.position[2] + fz * 6.0f;
                            }
                            ts << "C " << wt.position[0] << ' ' << wt.position[1] << ' ' << wt.position[2]
                               << ' ' << tx << ' ' << ty << ' ' << tz << ' ' << e.camera.fovDeg << '\n';
                            wroteCam = true;
                        }
                        if (e.light.enabled && e.light.type != LightType::Directional && pointLightCount < 8) {
                            const TransformComponent wt = androidScene.ComputeWorldTransform(e.id);
                            ts << "L " << wt.position[0] << ' ' << wt.position[1] << ' ' << wt.position[2]
                               << ' ' << e.light.color[0] << ' ' << e.light.color[1] << ' ' << e.light.color[2]
                               << ' ' << e.light.intensity << ' ' << e.light.range << '\n';
                            ++pointLightCount;
                        }
                        if (!e.visible || e.primitive == PrimitiveType::Empty || e.camera.enabled || e.light.enabled) {
                            continue;
                        }
                        const TransformComponent wt = androidScene.ComputeWorldTransform(e.id);
                        const int meshIdx = getOrExportMesh(e);
                        const int texIdx = getOrExportTex(e.material.texturePath);
                        const float emR = e.material.emissiveColor[0] * e.material.emissiveIntensity;
                        const float emG = e.material.emissiveColor[1] * e.material.emissiveIntensity;
                        const float emB = e.material.emissiveColor[2] * e.material.emissiveIntensity;
                        ts << "E "
                           << wt.position[0] << ' ' << wt.position[1] << ' ' << wt.position[2] << ' '
                           << wt.rotationDeg[0] << ' ' << wt.rotationDeg[1] << ' ' << wt.rotationDeg[2] << ' '
                           << wt.scale[0] << ' ' << wt.scale[1] << ' ' << wt.scale[2] << ' '
                           << e.material.baseColor[0] << ' ' << e.material.baseColor[1] << ' ' << e.material.baseColor[2] << ' '
                           << e.material.roughness << ' ' << e.material.metallic << ' '
                           << emR << ' ' << emG << ' ' << emB << ' '
                           << meshIdx << ' ' << texIdx << '\n';
                    }
                    sf.close();
                }
            }
        }

        QStringList jdkCandidates{ qEnvironmentVariable("JAVA_HOME") };
        if (!piModulesDir.isEmpty()) {
            const QDir jdkMod(QDir(piModulesDir).filePath("jdk17"));
            if (jdkMod.exists()) {
                jdkCandidates << jdkMod.absolutePath();
                for (const QString& sub : jdkMod.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    jdkCandidates << jdkMod.filePath(sub);
                }
            }
        }
        const QString javaHome = firstExistingDir(jdkCandidates);

        QStringList gradleCandidates{
            QStandardPaths::findExecutable("gradle.bat"),
            QStandardPaths::findExecutable("gradle")
        };
        if (!piModulesDir.isEmpty()) {
            const QDir gMod(QDir(piModulesDir).filePath("gradle"));
            if (gMod.exists()) {
                gradleCandidates << gMod.filePath("bin/gradle.bat");
                for (const QString& sub : gMod.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    gradleCandidates << QDir(gMod.filePath(sub)).filePath("bin/gradle.bat");
                }
            }
        }
        const QString gradleExe = firstExistingFile(gradleCandidates);

        // Write local.properties with sdk.dir only (ndkPath/ndkVersion are set cleanly in app/build.gradle.kts)
        if (!sdkHome.isEmpty()) {
            QFile lp(QDir(outRoot).filePath("local.properties"));
            if (lp.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
                lp.write(("sdk.dir=" + QDir::fromNativeSeparators(sdkHome) + "\n").toUtf8());
                lp.close();
            }
        }

        if (cfg.androidBuildApk) {
            const bool hasJava = !javaHome.isEmpty() || !QStandardPaths::findExecutable("java").isEmpty();
            if (!hasJava) {
                outError = "Java JDK not found. Install 'Java JDK 17 (Eclipse Temurin)' from Pi Works Launcher -> Modules (Platforms) and try again.";
                outExePath = QDir(outRoot).filePath("app/build.gradle.kts");
                return false;
            }
            if (gradleExe.isEmpty()) {
                outError = "Gradle not found. Install 'Gradle 8.10.2' from Pi Works Launcher -> Modules (Platforms) and try again.";
                outExePath = QDir(outRoot).filePath("app/build.gradle.kts");
                return false;
            }
            if (sdkHome.isEmpty() || ndkHome.isEmpty()) {
                outError = "Android SDK or NDK missing (SDK: " + (sdkHome.isEmpty() ? "missing" : sdkHome) +
                           ", NDK: " + (ndkHome.isEmpty() ? "missing" : ndkHome) +
                           "). Install Android NDK from Pi Works Launcher -> Modules.";
                outExePath = QDir(outRoot).filePath("app/build.gradle.kts");
                return false;
            }

            QProcess proc;
            proc.setWorkingDirectory(outRoot);
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            if (!javaHome.isEmpty()) {
                env.insert("JAVA_HOME", javaHome);
                env.insert("PATH", QDir(javaHome).filePath("bin") + ";" + env.value("PATH"));
            }
            env.insert("ANDROID_HOME", sdkHome);
            env.insert("ANDROID_SDK_ROOT", sdkHome);
            env.insert("ANDROID_NDK_HOME", ndkHome);
            proc.setProcessEnvironment(env);

            proc.start(gradleExe, QStringList{"assembleDebug", "--no-daemon"});
            if (proc.waitForFinished(600000) && proc.exitCode() == 0) {
                const QString apkPath = QDir(outRoot).filePath("app/build/outputs/apk/debug/app-debug.apk");
                if (QFileInfo::exists(apkPath)) {
                    const QString cleanApk = QDir(outRoot).filePath(safeName + ".apk");
                    if (QFile::exists(cleanApk)) QFile::remove(cleanApk);
                    if (QFile::copy(apkPath, cleanApk)) {
                        outExePath = cleanApk;
                    } else {
                        outExePath = apkPath;
                    }
                    return true;
                }
            }
            const QString errOut = QString::fromUtf8(proc.readAllStandardError() + proc.readAllStandardOutput()).trimmed();
            outError = "Android project generated, but Gradle APK build failed:\n" + errOut.right(600);
            outExePath = QDir(outRoot).filePath("app/build.gradle.kts");
            return false;
        }
        outExePath = QDir(outRoot).filePath("app/build.gradle.kts");
        return true;
    }

    if (cfg.targetPlatform == ExportTargetPlatform::Linux) {
        const QString prebuilt = QDir(engineRoot).filePath("build-linux/PiRuntime");
        if (QFileInfo::exists(prebuilt)) {
            const QString dst = QDir(outRoot).filePath(safeName);
            if (QFile::exists(dst)) QFile::remove(dst);
            QFile::copy(prebuilt, dst);
            QFile::setPermissions(dst, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther);
        }
        const QString buildScriptSrc = QDir(engineRoot).filePath("Platform/Linux/build_linux.sh");
        if (QFileInfo::exists(buildScriptSrc)) {
            const QString dst = QDir(outRoot).filePath("build_linux.sh");
            if (QFile::exists(dst)) QFile::remove(dst);
            QFile::copy(buildScriptSrc, dst);
        }
        QFile launch(QDir(outRoot).filePath("launch.sh"));
        if (launch.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            launch.write(QString("#!/usr/bin/env bash\nDIR=\"$(cd \"$(dirname \"$0\")\" && pwd)\"\nexec \"$DIR/%1\" --pak \"$DIR/game.pak\" --backend vulkan \"$@\"\n").arg(safeName).toUtf8());
            launch.close();
            launch.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther);
        }
        const QString desktopSrc = QDir(engineRoot).filePath("Platform/Linux/PiGame.desktop.in");
        const QString desktopDst = QDir(outRoot).filePath(safeName + ".desktop");
        if (QFileInfo::exists(desktopSrc)) {
            if (QFile::exists(desktopDst)) QFile::remove(desktopDst);
            QFile::copy(desktopSrc, desktopDst);
            SubstituteTokensInDir(outRoot, {{"{{APP_NAME}}", appDisplay}});
        }
        outExePath = QDir(outRoot).filePath("launch.sh");
        return true;
    }

    if (cfg.targetPlatform == ExportTargetPlatform::MacOS) {
        const QString appBundle = QDir(outRoot).filePath(safeName + ".app");
        const QString contentsDir = QDir(appBundle).filePath("Contents");
        const QString macOsDir = QDir(contentsDir).filePath("MacOS");
        const QString resDir = QDir(contentsDir).filePath("Resources");
        QDir().mkpath(macOsDir);
        QDir().mkpath(resDir);

        const QString bundlePak = QDir(resDir).filePath("game.pak");
        if (QFile::exists(bundlePak)) QFile::remove(bundlePak);
        QFile::rename(pakDst, bundlePak);

        const QString plistSrc = QDir(engineRoot).filePath("Platform/macOS/Info.plist.in");
        const QString plistDst = QDir(contentsDir).filePath("Info.plist");
        if (QFileInfo::exists(plistSrc)) {
            if (QFile::exists(plistDst)) QFile::remove(plistDst);
            QFile::copy(plistSrc, plistDst);
            SubstituteTokensInDir(contentsDir, {
                {"{{EXECUTABLE_NAME}}", safeName},
                {"{{BUNDLE_ID}}", "com.piengine." + safeName.toLower()},
                {"{{APP_NAME}}", appDisplay}
            });
        }
        const QString macPrebuilt = QDir(engineRoot).filePath("build-macos/PiRuntime.app/Contents/MacOS/PiRuntime");
        if (QFileInfo::exists(macPrebuilt)) {
            const QString dst = QDir(macOsDir).filePath(safeName);
            if (QFile::exists(dst)) QFile::remove(dst);
            QFile::copy(macPrebuilt, dst);
        }
        const QString buildScriptSrc = QDir(engineRoot).filePath("Platform/macOS/build_macos.sh");
        if (QFileInfo::exists(buildScriptSrc)) {
            const QString dst = QDir(outRoot).filePath("build_macos.sh");
            if (QFile::exists(dst)) QFile::remove(dst);
            QFile::copy(buildScriptSrc, dst);
        }
        outExePath = appBundle;
        return true;
    }

    outExePath = exeDst;
    return true;
}

ExportGameDialog::ExportGameDialog(
    const QString& defaultTitle,
    const QString& startupScenePath,
    const QString& projectRootDir,
    QWidget* parent)
    : QDialog(parent),
      startupScenePath_(startupScenePath),
      projectRootDir_(projectRootDir) {
    setWindowTitle("Export Standalone Game");
    setMinimumWidth(560);
    setStyleSheet(
        "QDialog { background: #101319; color: #e8ecf5; }"
        "QLabel { color: #b8c2d4; font-size: 12px; }"
        "QLineEdit, QComboBox { background: #161a23; color: #eef2fa; border: none; border-radius: 6px; padding: 6px 10px; min-height: 22px; }"
        "QComboBox QAbstractItemView { background: #161a23; color: #eef2fa; selection-background-color: #3975d6; }"
        "QCheckBox { color: #d6dce8; spacing: 6px; }"
        "QPushButton { background: #1f2532; color: #e8ecf5; border: none; border-radius: 6px; padding: 6px 12px; font-weight: 600; }"
        "QPushButton:hover { background: #2b3344; }"
        "QPushButton#primaryBtn { background: #3975d6; color: #ffffff; padding: 7px 16px; }"
        "QPushButton#primaryBtn:hover { background: #4683e3; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(12);

    auto* titleLbl = new QLabel("Export Standalone Game");
    titleLbl->setStyleSheet("color: #f4f6fb; font-size: 16px; font-weight: 700;");
    root->addWidget(titleLbl);

    auto* form = new QFormLayout();
    form->setSpacing(9);

    titleEdit_ = new QLineEdit(defaultTitle.isEmpty() ? QString("MyPiGame") : defaultTitle);
    form->addRow("Game Title", titleEdit_);

    platformCombo_ = new QComboBox();
    platformCombo_->addItem("Windows (x64 .exe + encrypted .pak — Playable)", static_cast<int>(ExportTargetPlatform::Windows));
    platformCombo_->addItem("Android (GLES3 Visual Preview — no script/physics/audio)", static_cast<int>(ExportTargetPlatform::Android));
    platformCombo_->addItem("Linux (Package scaffold — no gameplay loop yet)", static_cast<int>(ExportTargetPlatform::Linux));
    platformCombo_->addItem("macOS (Package scaffold — no gameplay loop yet)", static_cast<int>(ExportTargetPlatform::MacOS));
    form->addRow("Target Platform", platformCombo_);

    androidPkgLabel_ = new QLabel("Android Package");
    androidPkgEdit_ = new QLineEdit("com.piengine.game");
    androidPkgLabel_->setVisible(false);
    androidPkgEdit_->setVisible(false);
    form->addRow(androidPkgLabel_, androidPkgEdit_);

    androidBuildApkLabel_ = new QLabel("APK Build");
    androidBuildApkCheck_ = new QCheckBox("Build real .apk via Gradle (requires JDK + NDK + SDK)");
    androidBuildApkCheck_->setChecked(true);
    androidBuildApkLabel_->setVisible(false);
    androidBuildApkCheck_->setVisible(false);
    form->addRow(androidBuildApkLabel_, androidBuildApkCheck_);

    androidToolchainLabel_ = new QLabel();
    androidToolchainLabel_->setWordWrap(true);
    androidToolchainLabel_->setStyleSheet("color: #8ea1bf; font-size: 11px;");
    androidToolchainLabel_->setVisible(false);
    form->addRow("", androidToolchainLabel_);

    auto updatePlatformUi = [this]() {
        const auto plat = static_cast<ExportTargetPlatform>(platformCombo_->currentData().toInt());
        const bool isAndroid = (plat == ExportTargetPlatform::Android);
        const bool isDesktop = (plat == ExportTargetPlatform::Windows || plat == ExportTargetPlatform::Linux || plat == ExportTargetPlatform::MacOS);
        androidPkgLabel_->setVisible(isAndroid);
        androidPkgEdit_->setVisible(isAndroid);
        androidBuildApkLabel_->setVisible(isAndroid);
        androidBuildApkCheck_->setVisible(isAndroid);
        androidToolchainLabel_->setVisible(isAndroid);
        if (resLabel_) resLabel_->setVisible(isDesktop);
        if (resCombo_) resCombo_->setVisible(isDesktop);
        if (fullscreenCheck_) fullscreenCheck_->setVisible(isDesktop);
        if (isAndroid) {
            const QString localApp = qEnvironmentVariable("LOCALAPPDATA");
            const bool hasJava = !qEnvironmentVariable("JAVA_HOME").isEmpty() ||
                                 !QStandardPaths::findExecutable("java").isEmpty() ||
                                 (!localApp.isEmpty() && QDir(localApp + "/PiWorks/Modules/jdk17").exists());
            const bool hasGradle = !QStandardPaths::findExecutable("gradle.bat").isEmpty() ||
                                   !QStandardPaths::findExecutable("gradle").isEmpty() ||
                                   (!localApp.isEmpty() && QDir(localApp + "/PiWorks/Modules/gradle").exists());
            const bool hasSdk = !qEnvironmentVariable("ANDROID_HOME").isEmpty() ||
                                !qEnvironmentVariable("ANDROID_SDK_ROOT").isEmpty() ||
                                (!localApp.isEmpty() && QDir(localApp + "/Android/Sdk").exists());
            const bool hasNdk = !qEnvironmentVariable("ANDROID_NDK_HOME").isEmpty() ||
                                !qEnvironmentVariable("ANDROID_NDK_ROOT").isEmpty() ||
                                (!localApp.isEmpty() && QDir(localApp + "/PiWorks/Modules/android-ndk").exists());
            androidToolchainLabel_->setText(QString("Toolchain: Java %1 · Gradle %2 · SDK %3 · NDK %4")
                .arg(hasJava ? "OK" : "MISSING",
                     hasGradle ? "OK" : "MISSING",
                     hasSdk ? "OK" : "MISSING",
                     hasNdk ? "OK" : "MISSING"));
        }
    };
    connect(platformCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [updatePlatformUi](int) {
        updatePlatformUi();
    });

    auto* sceneRow = new QHBoxLayout();
    sceneRow->setSpacing(6);
    sceneCombo_ = new QComboBox();
    auto* browseSceneBtn = new QPushButton("Browse...");
    connect(browseSceneBtn, &QPushButton::clicked, this, &ExportGameDialog::OnBrowseScene);
    sceneRow->addWidget(sceneCombo_, 1);
    sceneRow->addWidget(browseSceneBtn);
    form->addRow("Startup Scene", sceneRow);

    auto* dirRow = new QHBoxLayout();
    dirRow->setSpacing(6);
    const QString defOut = projectRootDir.isEmpty()
        ? QDir::currentPath() + "/Exports"
        : QDir(projectRootDir).filePath("Exports");
    outDirEdit_ = new QLineEdit(QDir::cleanPath(defOut));
    auto* browseBtn = new QPushButton("Browse...");
    connect(browseBtn, &QPushButton::clicked, this, &ExportGameDialog::OnBrowseOutput);
    dirRow->addWidget(outDirEdit_, 1);
    dirRow->addWidget(browseBtn);
    form->addRow("Output Folder", dirRow);

    resLabel_ = new QLabel("Resolution");
    resCombo_ = new QComboBox();
    resCombo_->addItem("1280 x 720 (HD)", QSize(1280, 720));
    resCombo_->addItem("1920 x 1080 (Full HD)", QSize(1920, 1080));
    resCombo_->addItem("2560 x 1440 (QHD)", QSize(2560, 1440));
    form->addRow(resLabel_, resCombo_);

    msaaCombo_ = new QComboBox();
    msaaCombo_->addItem("Off (1x)", 1);
    msaaCombo_->addItem("2x MSAA", 2);
    msaaCombo_->addItem("4x MSAA", 4);
    msaaCombo_->addItem("8x MSAA", 8);
    msaaCombo_->addItem("16x MSAA", 16);
    msaaCombo_->setCurrentIndex(2);
    form->addRow("Anti-Aliasing", msaaCombo_);

    fullscreenCheck_ = new QCheckBox("Launch in borderless fullscreen (F11 / Alt+Enter toggles)");
    form->addRow("", fullscreenCheck_);
    root->addLayout(form);

    // Loading Screen Customization Section
    auto* loadHeader = new QLabel("Loading Screen");
    loadHeader->setStyleSheet("color: #dfe6f4; font-size: 13px; font-weight: 700; margin-top: 6px;");
    root->addWidget(loadHeader);

    auto* loadForm = new QFormLayout();
    loadForm->setSpacing(9);

    compilingTextEdit_ = new QLineEdit("Compiling Shaders...");
    loadForm->addRow("Compiling Text", compilingTextEdit_);

    loadingTextEdit_ = new QLineEdit("Loading Shaders...");
    loadForm->addRow("Loading Text", loadingTextEdit_);

    auto* colorRow = new QHBoxLayout();
    colorRow->setSpacing(8);
    bgColorBtn_ = new QPushButton();
    accentColorBtn_ = new QPushButton();
    bgColorBtn_->setFixedWidth(120);
    accentColorBtn_->setFixedWidth(120);
    connect(bgColorBtn_, &QPushButton::clicked, this, &ExportGameDialog::OnPickBgColor);
    connect(accentColorBtn_, &QPushButton::clicked, this, &ExportGameDialog::OnPickAccentColor);
    colorRow->addWidget(new QLabel("Background"));
    colorRow->addWidget(bgColorBtn_);
    colorRow->addSpacing(12);
    colorRow->addWidget(new QLabel("Accent"));
    colorRow->addWidget(accentColorBtn_);
    colorRow->addStretch(1);
    loadForm->addRow("Colors", colorRow);

    auto* bgImgRow = new QHBoxLayout();
    bgImgRow->setSpacing(6);
    bgImageEdit_ = new QLineEdit();
    bgImageEdit_->setPlaceholderText("Optional PNG background image");
    auto* browseBgBtn = new QPushButton("Browse...");
    auto* clearBgBtn = new QPushButton("Clear");
    connect(browseBgBtn, &QPushButton::clicked, this, &ExportGameDialog::OnBrowseBgImage);
    connect(clearBgBtn, &QPushButton::clicked, this, &ExportGameDialog::OnClearBgImage);
    bgImgRow->addWidget(bgImageEdit_, 1);
    bgImgRow->addWidget(browseBgBtn);
    bgImgRow->addWidget(clearBgBtn);
    loadForm->addRow("Background PNG", bgImgRow);

    root->addLayout(loadForm);

    statusLabel_ = new QLabel();
    statusLabel_->setWordWrap(true);
    statusLabel_->setVisible(false);
    statusLabel_->setStyleSheet("color: #7c869a; font-size: 11px;");
    root->addWidget(statusLabel_);

    auto* btnRow = new QHBoxLayout();
    openFolderBtn_ = new QPushButton("Open Folder");
    openFolderBtn_->setVisible(false);
    connect(openFolderBtn_, &QPushButton::clicked, this, &ExportGameDialog::OnOpenOutputFolder);
    btnRow->addWidget(openFolderBtn_);
    btnRow->addStretch(1);

    auto* closeBtn = new QPushButton("Close");
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    exportBtn_ = new QPushButton("Export Game");
    exportBtn_->setObjectName("primaryBtn");
    connect(exportBtn_, &QPushButton::clicked, this, &ExportGameDialog::OnExportClicked);
    btnRow->addWidget(closeBtn);
    btnRow->addWidget(exportBtn_);
    root->addLayout(btnRow);

    PopulateProjectScenes(startupScenePath_);
    ApplyColorSwatch(bgColorBtn_, bgColorHex_);
    ApplyColorSwatch(accentColorBtn_, accentColorHex_);
    LoadProjectExportSettings();
}

void ExportGameDialog::PopulateProjectScenes(const QString& preferredScene) {
    sceneCombo_->clear();
    QStringList found;
    auto add = [&](const QString& p) {
        const QString clean = QDir::cleanPath(p);
        if (!clean.isEmpty() && QFileInfo::exists(clean) && !found.contains(clean, Qt::CaseInsensitive)) {
            found.push_back(clean);
            sceneCombo_->addItem(QFileInfo(clean).fileName(), clean);
        }
    };
    add(preferredScene);
    QString rootDir = projectRootDir_;
    if (rootDir.isEmpty() && !preferredScene.isEmpty()) {
        QDir d = QFileInfo(preferredScene).dir();
        if (d.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) d.cdUp();
        rootDir = d.absolutePath();
    }
    for (const QString& sdir : {rootDir, QDir(rootDir).filePath("Scenes")}) {
        if (sdir.isEmpty() || !QDir(sdir).exists()) continue;
        QDirIterator it(sdir, QStringList{"*.piscene"}, QDir::Files);
        while (it.hasNext()) add(it.next());
    }
    const int idx = sceneCombo_->findData(QDir::cleanPath(preferredScene));
    if (idx >= 0) sceneCombo_->setCurrentIndex(idx);
}

void ExportGameDialog::ApplyColorSwatch(QPushButton* btn, const QString& hexColor) {
    if (!btn) return;
    QColor c(hexColor);
    if (!c.isValid()) c = QColor("#0B0E15");
    const bool light = c.lightnessF() > 0.55;
    btn->setText(c.name().toUpper());
    btn->setStyleSheet(QString(
        "QPushButton { background: %1; color: %2; border: 1px solid #2f3a52; border-radius: 6px; padding: 5px 10px; font-weight: 600; }")
        .arg(c.name(), light ? "#11151d" : "#eef2fa"));
}

void ExportGameDialog::LoadProjectExportSettings() {
    QString rootDir = projectRootDir_;
    if (rootDir.isEmpty() && !startupScenePath_.isEmpty()) {
        QDir d = QFileInfo(startupScenePath_).dir();
        if (d.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) d.cdUp();
        rootDir = d.absolutePath();
    }
    if (rootDir.isEmpty()) return;
    QFile f(QDir(rootDir).filePath("export_settings.json"));
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    if (obj.contains("compilingText")) compilingTextEdit_->setText(obj.value("compilingText").toString("Compiling Shaders..."));
    if (obj.contains("loadingText")) loadingTextEdit_->setText(obj.value("loadingText").toString("Loading Shaders..."));
    if (obj.contains("loadingBgColor")) {
        bgColorHex_ = obj.value("loadingBgColor").toString("#0B0E15");
        ApplyColorSwatch(bgColorBtn_, bgColorHex_);
    }
    if (obj.contains("loadingAccentColor")) {
        accentColorHex_ = obj.value("loadingAccentColor").toString("#3975d6");
        ApplyColorSwatch(accentColorBtn_, accentColorHex_);
    }
    if (obj.contains("loadingBgImagePath")) bgImageEdit_->setText(obj.value("loadingBgImagePath").toString());
    if (obj.contains("startupScenePath")) {
        const QString savedSc = obj.value("startupScenePath").toString();
        if (QFileInfo::exists(savedSc)) PopulateProjectScenes(savedSc);
    }
}

void ExportGameDialog::SaveProjectExportSettings() const {
    QString rootDir = projectRootDir_;
    if (rootDir.isEmpty() && !startupScenePath_.isEmpty()) {
        QDir d = QFileInfo(startupScenePath_).dir();
        if (d.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) d.cdUp();
        rootDir = d.absolutePath();
    }
    if (rootDir.isEmpty()) return;
    QJsonObject obj;
    obj["startupScenePath"] = sceneCombo_->currentData().toString();
    obj["compilingText"] = compilingTextEdit_->text().trimmed();
    obj["loadingText"] = loadingTextEdit_->text().trimmed();
    obj["loadingBgColor"] = bgColorHex_;
    obj["loadingAccentColor"] = accentColorHex_;
    obj["loadingBgImagePath"] = bgImageEdit_->text().trimmed();
    QFile f(QDir(rootDir).filePath("export_settings.json"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    }
}

void ExportGameDialog::OnBrowseOutput() {
    const QString d = QFileDialog::getExistingDirectory(this, "Choose Export Output Folder", outDirEdit_->text());
    if (!d.isEmpty()) outDirEdit_->setText(QDir::cleanPath(d));
}

void ExportGameDialog::OnBrowseScene() {
    const QString f = QFileDialog::getOpenFileName(this, "Choose Startup Scene", projectRootDir_, "Pi Scene (*.piscene)");
    if (!f.isEmpty()) PopulateProjectScenes(f);
}

void ExportGameDialog::OnBrowseBgImage() {
    const QString f = QFileDialog::getOpenFileName(this, "Choose Loading Background PNG", projectRootDir_, "PNG Image (*.png)");
    if (!f.isEmpty()) bgImageEdit_->setText(QDir::cleanPath(f));
}

void ExportGameDialog::OnClearBgImage() {
    bgImageEdit_->clear();
}

void ExportGameDialog::OnPickBgColor() {
    const QColor c = QColorDialog::getColor(QColor(bgColorHex_), this, "Loading Screen Background Color");
    if (c.isValid()) {
        bgColorHex_ = c.name().toUpper();
        ApplyColorSwatch(bgColorBtn_, bgColorHex_);
    }
}

void ExportGameDialog::OnPickAccentColor() {
    const QColor c = QColorDialog::getColor(QColor(accentColorHex_), this, "Loading Screen Spinner Color");
    if (c.isValid()) {
        accentColorHex_ = c.name().toUpper();
        ApplyColorSwatch(accentColorBtn_, accentColorHex_);
    }
}

ExportGameDialog::~ExportGameDialog() {
    busyTimer_.stop();
    if (exportThread_.joinable()) {
        exportThread_.join();
    }
}

void ExportGameDialog::OnExportClicked() {
    if (exporting_) return;
    if (exportThread_.joinable()) {
        exportThread_.join();
    }
    exporting_ = true;
    exportStart_ = std::chrono::steady_clock::now();
    exportBtn_->setEnabled(false);
    openFolderBtn_->setVisible(false);
    statusLabel_->setVisible(true);
    statusLabel_->setStyleSheet("color: #7eb0ff; font-size: 11px;");
    statusLabel_->setText("Busy for 0.0s — Packaging & encrypting game.pak...");

    const QSize res = resCombo_->currentData().toSize();
    ExportConfig cfg;
    cfg.gameTitle = titleEdit_->text().trimmed();
    cfg.targetPlatform = static_cast<ExportTargetPlatform>(platformCombo_->currentData().toInt());
    cfg.androidPackageId = androidPkgEdit_->text().trimmed();
    cfg.androidBuildApk = androidBuildApkCheck_ && androidBuildApkCheck_->isChecked();
    cfg.outputDir = outDirEdit_->text().trimmed();
    cfg.startupScenePath = sceneCombo_->currentData().toString();
    if (cfg.startupScenePath.isEmpty()) cfg.startupScenePath = startupScenePath_;
    cfg.projectRootDir = projectRootDir_;
    cfg.width = static_cast<uint32_t>(res.width());
    cfg.height = static_cast<uint32_t>(res.height());
    cfg.fullscreen = fullscreenCheck_->isChecked();
    cfg.msaaSamples = static_cast<uint32_t>(msaaCombo_->currentData().toInt());
    cfg.compilingText = compilingTextEdit_->text().trimmed();
    cfg.loadingText = loadingTextEdit_->text().trimmed();
    cfg.loadingBgColor = bgColorHex_;
    cfg.loadingAccentColor = accentColorHex_;
    cfg.loadingBgImagePath = bgImageEdit_->text().trimmed();

    SaveProjectExportSettings();

    disconnect(&busyTimer_, nullptr, this, nullptr);
    connect(&busyTimer_, &QTimer::timeout, this, [this]() {
        if (!exporting_) return;
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - exportStart_).count();
        statusLabel_->setText(QString("Busy for %1s — Packaging & encrypting game.pak...").arg(sec, 0, 'f', 1));
    });
    busyTimer_.start(100);

    exportThread_ = std::thread([this, cfg]() {
        QString exePath, err;
        const bool ok = ExportStandaloneGame(cfg, exePath, err);
        QMetaObject::invokeMethod(this, [this, ok, exePath, err]() {
            busyTimer_.stop();
            exporting_ = false;
            if (exportThread_.joinable()) exportThread_.join();
            if (ok) {
                lastExportDir_ = QFileInfo(exePath).absolutePath();
                statusLabel_->setStyleSheet("color: #6ad39a; font-size: 11px;");
                statusLabel_->setText("Exported & encrypted cleanly:\n" + exePath);
                openFolderBtn_->setVisible(true);
            } else {
                statusLabel_->setStyleSheet("color: #f26b6b; font-size: 11px;");
                statusLabel_->setText("Export failed: " + err);
            }
            exportBtn_->setEnabled(true);
        }, Qt::QueuedConnection);
    });
}

void ExportGameDialog::OnOpenOutputFolder() {
    if (!lastExportDir_.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(lastExportDir_));
    }
}

} // namespace Pi
