#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QIcon>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QHBoxLayout;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace Pi {

class FilePanelWidget : public QWidget {
    Q_OBJECT

public:
    explicit FilePanelWidget(QWidget* parent = nullptr);

    void SetRootDirectory(const QString& rootDir);
    void NavigateTo(const QString& dirPath, bool recordHistory = true);
    void Refresh();

    QString RootDirectory() const { return rootDir_; }
    QString CurrentDirectory() const { return currentDir_; }

signals:
    void openSceneRequested(const QString& filePath);
    void openBlueprintRequested(const QString& filePath);
    void openScriptRequested(const QString& filePath);
    void openPrefabRequested(const QString& filePath);
    void openAnimationRequested(const QString& filePath);
    void applyMaterialRequested(const QString& filePath);
    void previewMaterialRequested(const QString& filePath);
    void spawnModelRequested(const QString& filePath);
    void applyTextureRequested(const QString& filePath);
    void attachAudioRequested(const QString& filePath);
    void attachScriptOrBlueprintRequested(const QString& filePath);
    void fileCreated(const QString& filePath);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void OnBack();
    void OnUp();
    void OnFolderTreeSelected();
    void OnItemDoubleClicked(QListWidgetItem* item);
    void OnContextMenu(const QPoint& pos);
    void OnSearchOrFilterChanged();
    void OnToggleViewMode();
    void OnShowAddMenu();

    void OnNewFolder();
    void OnNewBlueprint();
    void OnNewLuaScript();
    void OnNewMussScript();
    void OnNewMaterial();
    void OnNewScene();
    void OnImportAsset();
    void OnRenameSelected();
    void OnDuplicateSelected();
    void OnDeleteSelected();
    void OnRevealSelected();
    void OnCopySelectedPath();

private:
    void ApplyTheme();
    void RebuildFolderTree();
    void AddFolderChildren(QTreeWidgetItem* parentItem, const QString& dirPath);
    void RebuildBreadcrumbs();
    void RebuildFileList();
    QIcon IconForFile(const QString& fullPath, bool isDir);
    QString SelectedFilePath() const;
    bool MatchesFilter(const QString& fileName) const;
    void WatchDirectory(const QString& dirPath);

    QString rootDir_;
    QString currentDir_;
    QStringList backHistory_;
    bool gridMode_ = true;

    QPushButton* backBtn_ = nullptr;
    QPushButton* upBtn_ = nullptr;
    QHBoxLayout* breadcrumbLayout_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QComboBox* filterCombo_ = nullptr;
    QPushButton* viewToggleBtn_ = nullptr;
    QPushButton* addBtn_ = nullptr;

    QTreeWidget* folderTree_ = nullptr;
    QListWidget* fileList_ = nullptr;
    QFileSystemWatcher watcher_;
    QHash<QString, QIcon> thumbCache_;
};

} // namespace Pi
