#pragma once

#include <QString>
#include <vector>

namespace Pi {

struct ProjectTemplateInfo {
    QString id;
    QString name;
    QString description;
    QString rootDir;
    QString startupScene;
    int sortOrder = 100;
};

struct ScriptTemplateInfo {
    QString name;
    QString filePath;
};

struct ProjectInfo {
    QString name;
    QString rootDir;
    QString projectFilePath;
    QString startupScene;
    QString templateName;
    QString engineVersion = "0.1.0";
    QString lastOpenedIso;
};

class ProjectManager {
public:
    static QString DefaultProjectsRoot();
    static QString TemplatesRoot();
    static std::vector<ProjectTemplateInfo> DiscoverTemplates();
    static std::vector<ScriptTemplateInfo> DiscoverScriptTemplates(const QString& extension);
    static QString LoadScriptTemplateFile(const QString& filePath, const QString& entityName = QString());
    static QString StarterTemplatePath(const QString& relPath);

    static std::vector<ProjectInfo> LoadRecentProjects();
    static bool LoadProjectManifest(const QString& piprojPath, ProjectInfo& outInfo, QString& outError);
    static bool SaveProjectManifest(const ProjectInfo& info, QString& outError);
    static bool DiscoverProjectInDir(const QString& dirPath, ProjectInfo& outInfo);

    static void RegisterRecentProject(const ProjectInfo& info);
    static void RemoveRecentProject(const QString& rootDir);

    static bool CreateProject(
        const QString& rawName,
        const QString& parentDir,
        const ProjectTemplateInfo& tpl,
        ProjectInfo& outInfo,
        QString& outError);
};

} // namespace Pi
