#pragma once

#include "Editor/ProjectManager.hpp"

#include <QDialog>
#include <QPoint>

#include <vector>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace Pi {

class ProjectLauncherDialog : public QDialog {
    Q_OBJECT

public:
    explicit ProjectLauncherDialog(QWidget* parent = nullptr);

    const ProjectInfo& SelectedProject() const { return selectedProject_; }
    void ShowNewProjectTab() { OnShowNewProjectPage(); }

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private slots:
    void OnShowProjectsPage();
    void OnShowNewProjectPage();
    void OnOpenExistingBrowse();
    void OnBrowseLocation();
    void OnCreateProjectClicked();
    void OnSearchTextChanged(const QString& text);
    void OnUpdatePreviewPath();

private:
    void ApplyTheme();
    void RebuildProjectList(const QString& filterText);
    void SelectTemplateIndex(int idx);
    void AcceptWithProject(const ProjectInfo& info);

    std::vector<ProjectInfo> projects_;
    std::vector<ProjectTemplateInfo> templates_;
    int selectedTemplateIdx_ = -1;
    ProjectInfo selectedProject_{};

    bool dragging_ = false;
    QPoint dragOffset_;

    QPushButton* navProjectsBtn_ = nullptr;
    QPushButton* navNewBtn_ = nullptr;
    QStackedWidget* stack_ = nullptr;

    QLineEdit* searchEdit_ = nullptr;
    QVBoxLayout* projectListLayout_ = nullptr;

    std::vector<QPushButton*> templateCards_;
    QLineEdit* nameEdit_ = nullptr;
    QLineEdit* locationEdit_ = nullptr;
    QLabel* previewPathLabel_ = nullptr;
    QLabel* errorLabel_ = nullptr;
};

} // namespace Pi
