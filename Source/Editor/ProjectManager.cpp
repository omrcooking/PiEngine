#include "Editor/ProjectManager.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>

#include <algorithm>
#include <unordered_set>

namespace Pi {

namespace {

QString NormalizePath(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

QString SanitizeName(const QString& rawName) {
    QString s = rawName.trimmed();
    s.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
    while (s.endsWith('.') || s.endsWith(' ')) s.chop(1);
    return s;
}

std::vector<QString> ReadStoredRecentPaths() {
    QSettings settings("Pi Engine", "ProjectLauncher");
    const QString json = settings.value("recentProjectsJson", "[]").toString();
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    std::vector<QString> out;
    if (doc.isArray()) {
        for (const QJsonValue& v : doc.array()) {
            const QString p = NormalizePath(v.toString());
            if (!p.isEmpty()) out.push_back(p);
        }
    }
    return out;
}

void WriteStoredRecentPaths(const std::vector<QString>& paths) {
    QJsonArray arr;
    for (const QString& p : paths) arr.append(NormalizePath(p));
    QSettings settings("Pi Engine", "ProjectLauncher");
    settings.setValue("recentProjectsJson", QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
}

QString FindFirstSceneInDir(const QString& dirPath) {
    QDir dir(dirPath);
    const QString mainScene = dir.filePath("Scenes/Main.piscene");
    if (QFileInfo::exists(mainScene)) return NormalizePath(mainScene);
    const QStringList rootScenes = dir.entryList(QStringList{"*.piscene"}, QDir::Files, QDir::Name);
    if (!rootScenes.isEmpty()) return NormalizePath(dir.filePath(rootScenes.first()));
    QDir scenesDir(dir.filePath("Scenes"));
    if (scenesDir.exists()) {
        const QStringList sub = scenesDir.entryList(QStringList{"*.piscene"}, QDir::Files, QDir::Name);
        if (!sub.isEmpty()) return NormalizePath(scenesDir.filePath(sub.first()));
    }
    return {};
}

bool CopyDirectoryRecursive(const QString& srcDirPath, const QString& dstDirPath, const QStringList& skipNames) {
    QDir src(srcDirPath);
    if (!src.exists()) return false;
    QDir().mkpath(dstDirPath);

    for (const QFileInfo& entry : src.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (skipNames.contains(entry.fileName(), Qt::CaseInsensitive)) {
            continue;
        }
        const QString dstPath = QDir(dstDirPath).filePath(entry.fileName());
        if (entry.isDir()) {
            if (!CopyDirectoryRecursive(entry.absoluteFilePath(), dstPath, skipNames)) {
                return false;
            }
        } else {
            if (QFile::exists(dstPath)) QFile::remove(dstPath);
            if (!QFile::copy(entry.absoluteFilePath(), dstPath)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

QString ProjectManager::DefaultProjectsRoot() {
    const QStringList candidates{
        QDir::currentPath() + "/Projects",
        QDir(QCoreApplication::applicationDirPath()).filePath("../Projects"),
        QCoreApplication::applicationDirPath() + "/Projects"
    };
    for (const QString& c : candidates) {
        const QString clean = NormalizePath(c);
        if (QDir(clean).exists()) return clean;
    }
    const QString fallback = NormalizePath(QDir::currentPath() + "/Projects");
    QDir().mkpath(fallback);
    return fallback;
}

QString ProjectManager::TemplatesRoot() {
    const QStringList candidates{
        QCoreApplication::applicationDirPath() + "/Templates",
        QDir(QCoreApplication::applicationDirPath()).filePath("../Templates"),
        QDir::currentPath() + "/Templates"
    };
    for (const QString& c : candidates) {
        const QString clean = NormalizePath(c);
        if (QDir(clean).exists()) return clean;
    }
    return NormalizePath(QCoreApplication::applicationDirPath() + "/Templates");
}

std::vector<ProjectTemplateInfo> ProjectManager::DiscoverTemplates() {
    std::vector<ProjectTemplateInfo> out;
    const QString rootPath = TemplatesRoot();
    QDir root(rootPath);
    if (!root.exists()) return out;

    for (const QFileInfo& entry : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString tplDir = NormalizePath(entry.absoluteFilePath());
        const QString manifestPath = QDir(tplDir).filePath("template.json");
        if (!QFileInfo::exists(manifestPath)) continue;

        QFile f(manifestPath);
        if (!f.open(QIODevice::ReadOnly)) continue;
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) continue;

        const QJsonObject obj = doc.object();
        QString startupRel = obj.value("startupScene").toString("Scenes/Main.piscene");
        const QString startupAbs = QFileInfo(startupRel).isRelative()
            ? NormalizePath(QDir(tplDir).filePath(startupRel))
            : NormalizePath(startupRel);
        if (!QFileInfo::exists(startupAbs)) {
            continue;
        }

        ProjectTemplateInfo info;
        info.id = obj.value("id").toString(entry.fileName());
        info.name = obj.value("name").toString(entry.fileName());
        info.description = obj.value("description").toString();
        info.rootDir = tplDir;
        info.startupScene = startupAbs;
        info.sortOrder = obj.value("sortOrder").toInt(100);
        out.push_back(std::move(info));
    }

    std::sort(out.begin(), out.end(), [](const ProjectTemplateInfo& a, const ProjectTemplateInfo& b) {
        if (a.sortOrder != b.sortOrder) return a.sortOrder < b.sortOrder;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    // Always expose a built-in template-free Blank Project option so users can
    // create and open projects even when the external Templates/ directory is absent.
    bool hasBlank = false;
    for (const auto& t : out) {
        if (t.id.compare("blank", Qt::CaseInsensitive) == 0 ||
            t.id.compare("empty", Qt::CaseInsensitive) == 0) {
            hasBlank = true;
            break;
        }
    }
    if (!hasBlank || out.empty()) {
        ProjectTemplateInfo blank;
        blank.id = "blank";
        blank.name = "Blank Project";
        blank.description = "Start with a clean default scene (no external template files required).";
        blank.rootDir.clear();
        blank.startupScene.clear();
        blank.sortOrder = 0;
        out.insert(out.begin(), std::move(blank));
    }
    return out;
}

std::vector<ScriptTemplateInfo> ProjectManager::DiscoverScriptTemplates(const QString& extension) {
    std::vector<ScriptTemplateInfo> out;
    const QString ext = extension.trimmed().toLower();
    if (ext.isEmpty()) return out;

    const QString scriptsDir = NormalizePath(QDir(TemplatesRoot()).filePath("Scripts"));
    QDir dir(scriptsDir);
    if (!dir.exists()) return out;

    const QStringList entries = dir.entryList(QStringList{"*." + ext}, QDir::Files, QDir::Name);
    for (const QString& fileName : entries) {
        const QFileInfo fi(dir.filePath(fileName));
        QString label = fi.completeBaseName();
        label.replace('_', ' ');
        label.replace('-', ' ');
        bool capNext = true;
        for (int i = 0; i < label.size(); ++i) {
            if (label[i].isSpace()) {
                capNext = true;
            } else if (capNext) {
                label[i] = label[i].toUpper();
                capNext = false;
            }
        }
        out.push_back({label, NormalizePath(fi.absoluteFilePath())});
    }
    return out;
}

QString ProjectManager::LoadScriptTemplateFile(const QString& filePath, const QString& entityName) {
    if (filePath.isEmpty()) return {};
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    QString content = QString::fromUtf8(f.readAll());
    const QString replacement = entityName.trimmed().isEmpty() ? QStringLiteral("Entity") : entityName;
    content.replace("{{ENTITY}}", replacement);
    return content;
}

QString ProjectManager::StarterTemplatePath(const QString& relPath) {
    if (relPath.isEmpty()) return {};
    const QString full = NormalizePath(QDir(TemplatesRoot()).filePath(relPath));
    return QFileInfo::exists(full) ? full : QString();
}

bool ProjectManager::LoadProjectManifest(const QString& piprojPath, ProjectInfo& outInfo, QString& outError) {
    QFile file(piprojPath);
    if (!file.open(QIODevice::ReadOnly)) {
        outError = "Could not open project file: " + piprojPath;
        return false;
    }
    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        outError = "Invalid project manifest JSON: " + parseErr.errorString();
        return false;
    }
    const QJsonObject obj = doc.object();
    const QFileInfo fi(piprojPath);
    outInfo.rootDir = NormalizePath(fi.absolutePath());
    outInfo.projectFilePath = NormalizePath(fi.absoluteFilePath());
    outInfo.name = obj.value("name").toString(fi.dir().dirName());
    outInfo.templateName = obj.value("template").toString("Custom");
    outInfo.engineVersion = obj.value("engineVersion").toString("0.1.0");
    outInfo.lastOpenedIso = obj.value("lastOpened").toString();

    QString scenePath = obj.value("startupScene").toString();
    if (!scenePath.isEmpty() && QFileInfo(scenePath).isRelative()) {
        scenePath = QDir(outInfo.rootDir).filePath(scenePath);
    }
    if (scenePath.isEmpty() || !QFileInfo::exists(scenePath)) {
        scenePath = FindFirstSceneInDir(outInfo.rootDir);
    }
    outInfo.startupScene = NormalizePath(scenePath);
    return true;
}

bool ProjectManager::SaveProjectManifest(const ProjectInfo& info, QString& outError) {
    const QString root = NormalizePath(info.rootDir);
    QDir().mkpath(root);
    const QString filePath = info.projectFilePath.isEmpty()
        ? NormalizePath(QDir(root).filePath("project.piproj"))
        : NormalizePath(info.projectFilePath);

    QString relScene = info.startupScene;
    if (!relScene.isEmpty()) {
        relScene = NormalizePath(QDir(root).relativeFilePath(info.startupScene));
    }

    QJsonObject obj;
    obj["name"] = info.name;
    obj["template"] = info.templateName.isEmpty() ? "Custom" : info.templateName;
    obj["engineVersion"] = info.engineVersion.isEmpty() ? "0.1.0" : info.engineVersion;
    obj["startupScene"] = relScene;
    obj["lastOpened"] = info.lastOpenedIso.isEmpty()
        ? QDateTime::currentDateTime().toString(Qt::ISODate)
        : info.lastOpenedIso;

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        outError = "Could not write project manifest: " + filePath;
        return false;
    }
    file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return true;
}

bool ProjectManager::DiscoverProjectInDir(const QString& dirPath, ProjectInfo& outInfo) {
    QDir dir(dirPath);
    if (!dir.exists()) return false;
    const QStringList manifests = dir.entryList(QStringList{"*.piproj"}, QDir::Files, QDir::Name);
    if (!manifests.isEmpty()) {
        QString err;
        return LoadProjectManifest(dir.filePath(manifests.first()), outInfo, err);
    }
    const QString scene = FindFirstSceneInDir(dirPath);
    if (scene.isEmpty()) return false;
    outInfo.name = dir.dirName();
    outInfo.rootDir = NormalizePath(dir.absolutePath());
    outInfo.projectFilePath = NormalizePath(dir.filePath("project.piproj"));
    outInfo.startupScene = scene;
    outInfo.templateName = "Existing Scene";
    outInfo.engineVersion = "0.1.0";
    outInfo.lastOpenedIso = QFileInfo(scene).lastModified().toString(Qt::ISODate);
    return true;
}

std::vector<ProjectInfo> ProjectManager::LoadRecentProjects() {
    std::vector<ProjectInfo> result;
    std::unordered_set<std::string> seen;

    auto tryAdd = [&](const QString& dirPath) {
        const QString norm = NormalizePath(dirPath);
        const std::string key = norm.toLower().toStdString();
        if (seen.count(key)) return;
        ProjectInfo info;
        if (DiscoverProjectInDir(norm, info)) {
            seen.insert(key);
            result.push_back(std::move(info));
        }
    };

    for (const QString& p : ReadStoredRecentPaths()) {
        tryAdd(p);
    }

    QDir root(DefaultProjectsRoot());
    for (const QFileInfo& entry : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        tryAdd(entry.absoluteFilePath());
    }

    std::sort(result.begin(), result.end(), [](const ProjectInfo& a, const ProjectInfo& b) {
        return a.lastOpenedIso > b.lastOpenedIso;
    });
    return result;
}

void ProjectManager::RegisterRecentProject(const ProjectInfo& info) {
    ProjectInfo updated = info;
    updated.lastOpenedIso = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (QFileInfo::exists(updated.projectFilePath)) {
        QString err;
        SaveProjectManifest(updated, err);
    }
    const QString norm = NormalizePath(updated.rootDir);
    std::vector<QString> paths = ReadStoredRecentPaths();
    paths.erase(std::remove_if(paths.begin(), paths.end(), [&](const QString& p) {
        return p.compare(norm, Qt::CaseInsensitive) == 0;
    }), paths.end());
    paths.insert(paths.begin(), norm);
    if (paths.size() > 24) paths.resize(24);
    WriteStoredRecentPaths(paths);
}

void ProjectManager::RemoveRecentProject(const QString& rootDir) {
    const QString norm = NormalizePath(rootDir);
    std::vector<QString> paths = ReadStoredRecentPaths();
    paths.erase(std::remove_if(paths.begin(), paths.end(), [&](const QString& p) {
        return p.compare(norm, Qt::CaseInsensitive) == 0;
    }), paths.end());
    WriteStoredRecentPaths(paths);
}

bool ProjectManager::CreateProject(
    const QString& rawName,
    const QString& parentDir,
    const ProjectTemplateInfo& tpl,
    ProjectInfo& outInfo,
    QString& outError) {
    const QString cleanName = SanitizeName(rawName);
    if (cleanName.isEmpty()) {
        outError = "Enter a valid project name.";
        return false;
    }
    const QString parent = NormalizePath(parentDir.trimmed());
    if (parent.isEmpty()) {
        outError = "Choose a valid destination folder.";
        return false;
    }
    const QString rootDir = NormalizePath(QDir(parent).filePath(cleanName));
    const QString manifestPath = NormalizePath(QDir(rootDir).filePath("project.piproj"));
    if (QFileInfo::exists(manifestPath)) {
        outError = "A Pi Engine project already exists at that folder.";
        return false;
    }

    const bool hasTemplateDir = !tpl.rootDir.isEmpty() && QDir(tpl.rootDir).exists();
    if (hasTemplateDir) {
        if (!CopyDirectoryRecursive(tpl.rootDir, rootDir, QStringList{"template.json"})) {
            outError = "Failed to copy template files from: " + tpl.rootDir;
            return false;
        }
    }

    QDir dir;
    dir.mkpath(rootDir + "/Scenes");
    dir.mkpath(rootDir + "/Assets");
    dir.mkpath(rootDir + "/Scripts");
    dir.mkpath(rootDir + "/Blueprints");

    QString startupAbs;
    if (hasTemplateDir && !tpl.startupScene.isEmpty()) {
        QString relScene = QDir(tpl.rootDir).relativeFilePath(tpl.startupScene);
        startupAbs = NormalizePath(QDir(rootDir).filePath(relScene));
    }
    if (startupAbs.isEmpty() || !QFileInfo::exists(startupAbs)) {
        startupAbs = FindFirstSceneInDir(rootDir);
    }
    if (startupAbs.isEmpty() || !QFileInfo::exists(startupAbs)) {
        startupAbs = NormalizePath(QDir(rootDir).filePath("Scenes/Main.piscene"));
        Scene defaultScene;
        defaultScene.ResetToDefault();
        std::string serErr;
        if (!SceneSerializer::SaveToFile(defaultScene, startupAbs.toStdString(), serErr)) {
            outError = "Failed to create default startup scene: " + QString::fromStdString(serErr);
            return false;
        }
    }

    outInfo.name = cleanName;
    outInfo.rootDir = rootDir;
    outInfo.projectFilePath = manifestPath;
    outInfo.startupScene = startupAbs;
    outInfo.templateName = tpl.name.isEmpty() ? QStringLiteral("Blank Project") : tpl.name;
    outInfo.engineVersion = "0.1.0";
    outInfo.lastOpenedIso = QDateTime::currentDateTime().toString(Qt::ISODate);

    if (!SaveProjectManifest(outInfo, outError)) return false;
    RegisterRecentProject(outInfo);
    return true;
}

} // namespace Pi
