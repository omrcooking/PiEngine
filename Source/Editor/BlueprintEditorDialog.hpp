#pragma once

#include "Core/Blueprint.hpp"

#include <QDialog>
#include <QPointF>
#include <QString>

#include <vector>

class QGraphicsScene;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTabWidget;
class QTreeWidget;

namespace Pi {

class BlueprintGraphicsView;

class BlueprintEditorDialog : public QDialog {
    Q_OBJECT

public:
    explicit BlueprintEditorDialog(const QString& filePath = {}, QWidget* parent = nullptr);

    bool LoadFile(const QString& filePath);
    bool SaveFile();
    QString FilePath() const { return filePath_; }
    void SelectDrawerTab(int index);
    void FrameAllNodes();

signals:
    void blueprintSaved(const QString& filePath);

private slots:
    void OnSaveClicked();
    void OnSaveAsClicked();
    void OnCompileClicked();
    void OnToggleDrawerClicked();
    void OnAddVariableClicked();
    void OnRemoveVariableClicked();
    void OnSpawnVarGet();
    void OnSpawnVarSet();
    void OnPaletteSearchChanged(const QString& text);
    void OnUndo();
    void OnRedo();
    void OnDeleteSelected();
    void OnDuplicateSelected();

private:
    void ApplyDarkTheme();
    void BuildUi();
    void PopulatePalette(const QString& filterText = {});
    void RefreshVariableList();
    void RebuildScene();
    void PushUndoSnapshot();
    void ApplySnapshotJson(const std::string& json);
    void UpdateTitle();
    void ShowAddNodeMenu(const QPoint& globalPos, const QPointF& scenePos);
    void SpawnNodeAt(const std::string& typeId, const QPointF& scenePos, const std::string& varName = {});
    void MarkModified();

    friend class BlueprintGraphicsView;
    friend class BlueprintNodeItem;
    friend class BlueprintPinItem;

    QString filePath_;
    BlueprintGraph graph_;
    bool dirty_ = false;

    std::vector<std::string> undoStack_;
    std::vector<std::string> redoStack_;

    QGraphicsScene* scene_ = nullptr;
    BlueprintGraphicsView* view_ = nullptr;

    QLineEdit* paletteSearch_ = nullptr;
    QTreeWidget* paletteTree_ = nullptr;
    QListWidget* varList_ = nullptr;

    QLabel* compileStatusLabel_ = nullptr;
    QTabWidget* drawerTabs_ = nullptr;
    QPlainTextEdit* compileLogEdit_ = nullptr;
    QPlainTextEdit* generatedLuaEdit_ = nullptr;
};

} // namespace Pi
