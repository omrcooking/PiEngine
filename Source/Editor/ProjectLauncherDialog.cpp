#include "Editor/ProjectLauncherDialog.hpp"
#include "Editor/MaterialIcons.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace Pi {

namespace {

QPixmap LoadRoundedLogo(int logicalSize) {
    QPixmap src;
    const QStringList candidates{
        QCoreApplication::applicationDirPath() + "/Resources/pi_logo.png",
        QDir::currentPath() + "/Source/Editor/Resources/pi_logo.png"
    };
    for (const QString& p : candidates) {
        if (src.load(p)) break;
    }
    if (src.isNull()) return {};
    const int dpr = logicalSize * 2;
    QPixmap out(dpr, dpr);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, dpr, dpr), dpr * 0.22, dpr * 0.22);
    painter.setClipPath(path);
    painter.drawPixmap(QRect(0, 0, dpr, dpr), src);
    painter.end();
    out.setDevicePixelRatio(2.0);
    return out;
}

QString FormatLastOpened(const QString& iso) {
    if (iso.isEmpty()) return {};
    const QDateTime dt = QDateTime::fromString(iso, Qt::ISODate);
    if (!dt.isValid()) return {};
    return dt.toString("dd.MM.yyyy  HH:mm");
}

} // namespace

ProjectLauncherDialog::ProjectLauncherDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setModal(true);
    setFixedSize(960, 620);
    setWindowTitle("Pi Engine");

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        move(screen->availableGeometry().center() - rect().center());
    }

    ApplyTheme();

    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // -------------------------------------------------------------------------
    // Left Sidebar
    // -------------------------------------------------------------------------
    auto* sidebar = new QFrame();
    sidebar->setObjectName("Sidebar");
    sidebar->setFixedWidth(232);
    auto* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(20, 24, 20, 20);
    sideLayout->setSpacing(8);

    auto* brandRow = new QHBoxLayout();
    brandRow->setSpacing(12);
    auto* logoLbl = new QLabel();
    logoLbl->setFixedSize(40, 40);
    const QPixmap logo = LoadRoundedLogo(40);
    if (!logo.isNull()) {
        logoLbl->setPixmap(logo);
    } else {
        logoLbl->setText(QString::fromUtf8("\xCF\x80"));
        logoLbl->setAlignment(Qt::AlignCenter);
        logoLbl->setStyleSheet("background:#3975d6; color:#fff; font-size:22px; font-weight:700; border-radius:9px;");
    }
    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(0);
    auto* appTitle = new QLabel("Pi Engine");
    appTitle->setStyleSheet("color:#f2f5fb; font-size:18px; font-weight:700;");
    auto* appSub = new QLabel("Launcher");
    appSub->setStyleSheet("color:#7c869a; font-size:11px;");
    titleCol->addWidget(appTitle);
    titleCol->addWidget(appSub);
    brandRow->addWidget(logoLbl);
    brandRow->addLayout(titleCol, 1);
    sideLayout->addLayout(brandRow);

    sideLayout->addSpacing(22);

    navProjectsBtn_ = new QPushButton("Projects");
    navProjectsBtn_->setIcon(MaterialIcons::Get("folder", QColor("#e4e7ec"), 17));
    navProjectsBtn_->setIconSize(QSize(17, 17));
    navProjectsBtn_->setObjectName("NavBtn");
    navProjectsBtn_->setCheckable(true);
    navProjectsBtn_->setFixedHeight(38);
    navProjectsBtn_->setCursor(Qt::PointingHandCursor);
    sideLayout->addWidget(navProjectsBtn_);

    navNewBtn_ = new QPushButton("New Project");
    navNewBtn_->setIcon(MaterialIcons::Get("add_circle_outline", QColor("#e4e7ec"), 17));
    navNewBtn_->setIconSize(QSize(17, 17));
    navNewBtn_->setObjectName("NavBtn");
    navNewBtn_->setCheckable(true);
    navNewBtn_->setFixedHeight(38);
    navNewBtn_->setCursor(Qt::PointingHandCursor);
    sideLayout->addWidget(navNewBtn_);

    auto* openExistingBtn = new QPushButton("Open Existing...");
    openExistingBtn->setIcon(MaterialIcons::Get("folder_open", QColor("#e4e7ec"), 17));
    openExistingBtn->setIconSize(QSize(17, 17));
    openExistingBtn->setObjectName("NavBtn");
    openExistingBtn->setFixedHeight(38);
    openExistingBtn->setCursor(Qt::PointingHandCursor);
    sideLayout->addWidget(openExistingBtn);

    sideLayout->addStretch(1);

    outer->addWidget(sidebar);

    // -------------------------------------------------------------------------
    // Right Content Area
    // -------------------------------------------------------------------------
    auto* rightPanel = new QFrame();
    rightPanel->setObjectName("ContentPanel");
    auto* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    // Minimal frameless top bar with close button
    auto* topBar = new QWidget();
    topBar->setFixedHeight(44);
    auto* topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(24, 0, 12, 0);
    topLayout->addStretch(1);
    auto* closeBtn = new QPushButton();
    closeBtn->setIcon(MaterialIcons::Get("close", QColor("#c8ccd4"), 16));
    closeBtn->setIconSize(QSize(16, 16));
    closeBtn->setObjectName("CloseBtn");
    closeBtn->setFixedSize(34, 30);
    closeBtn->setCursor(Qt::PointingHandCursor);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    topLayout->addWidget(closeBtn);
    rightLayout->addWidget(topBar);

    stack_ = new QStackedWidget();
    rightLayout->addWidget(stack_, 1);
    outer->addWidget(rightPanel, 1);

    // --- Page 0: Projects ---
    auto* projectsPage = new QWidget();
    auto* pLayout = new QVBoxLayout(projectsPage);
    pLayout->setContentsMargins(28, 4, 28, 24);
    pLayout->setSpacing(14);

    auto* pHeaderRow = new QHBoxLayout();
    auto* pTitle = new QLabel("Projects");
    pTitle->setStyleSheet("color:#f2f5fb; font-size:22px; font-weight:700;");
    pHeaderRow->addWidget(pTitle);
    pHeaderRow->addStretch(1);

    searchEdit_ = new QLineEdit();
    searchEdit_->setPlaceholderText("Search projects...");
    searchEdit_->setFixedWidth(220);
    searchEdit_->setFixedHeight(32);
    pHeaderRow->addWidget(searchEdit_);

    auto* quickNewBtn = new QPushButton("New Project");
    quickNewBtn->setIcon(MaterialIcons::Get("add", QColor("#ffffff"), 16));
    quickNewBtn->setIconSize(QSize(16, 16));
    quickNewBtn->setObjectName("PrimaryBtn");
    quickNewBtn->setFixedHeight(32);
    quickNewBtn->setMinimumWidth(116);
    quickNewBtn->setCursor(Qt::PointingHandCursor);
    connect(quickNewBtn, &QPushButton::clicked, this, &ProjectLauncherDialog::OnShowNewProjectPage);
    pHeaderRow->addWidget(quickNewBtn);
    pLayout->addLayout(pHeaderRow);

    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    auto* listHost = new QWidget();
    listHost->setObjectName("ListHost");
    projectListLayout_ = new QVBoxLayout(listHost);
    projectListLayout_->setContentsMargins(0, 0, 6, 0);
    projectListLayout_->setSpacing(10);
    scroll->setWidget(listHost);
    pLayout->addWidget(scroll, 1);

    stack_->addWidget(projectsPage);

    // --- Page 1: New Project ---
    auto* newPage = new QWidget();
    auto* nLayout = new QVBoxLayout(newPage);
    nLayout->setContentsMargins(28, 4, 28, 24);
    nLayout->setSpacing(14);

    auto* nTitle = new QLabel("Create New Project");
    nTitle->setStyleSheet("color:#f2f5fb; font-size:22px; font-weight:700;");
    nLayout->addWidget(nTitle);

    auto* tplLabel = new QLabel("Template");
    tplLabel->setStyleSheet("color:#9aa4b8; font-size:12px; font-weight:600;");
    nLayout->addWidget(tplLabel);

    auto* tplRow = new QHBoxLayout();
    tplRow->setSpacing(12);
    templates_ = ProjectManager::DiscoverTemplates();
    if (templates_.empty()) {
        auto* emptyTpl = new QLabel("No templates found in: " + ProjectManager::TemplatesRoot());
        emptyTpl->setStyleSheet("color:#e08a58; font-size:12px; background:#1a1a1a; border-radius:8px; padding:18px;");
        emptyTpl->setWordWrap(true);
        tplRow->addWidget(emptyTpl, 1);
    } else {
        for (int i = 0; i < static_cast<int>(templates_.size()); ++i) {
            const ProjectTemplateInfo& tpl = templates_[static_cast<size_t>(i)];
            auto* card = new QPushButton();
            card->setObjectName("TemplateCard");
            card->setCheckable(true);
            card->setCursor(Qt::PointingHandCursor);
            card->setMinimumHeight(148);
            card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

            auto* cl = new QVBoxLayout(card);
            cl->setContentsMargins(16, 16, 16, 16);
            cl->setSpacing(8);
            auto* ct = new QLabel(tpl.name);
            ct->setStyleSheet("color:#f2f5fb; font-size:14px; font-weight:700; background:transparent;");
            ct->setWordWrap(true);
            auto* cd = new QLabel(tpl.description);
            cd->setStyleSheet("color:#8b95a8; font-size:11px; background:transparent;");
            cd->setWordWrap(true);
            cl->addWidget(ct);
            cl->addWidget(cd, 1);

            connect(card, &QPushButton::clicked, this, [this, i]() { SelectTemplateIndex(i); });
            tplRow->addWidget(card);
            templateCards_.push_back(card);
        }
    }
    nLayout->addLayout(tplRow);

    nLayout->addSpacing(6);

    auto* nameLbl = new QLabel("Project Name");
    nameLbl->setStyleSheet("color:#9aa4b8; font-size:12px; font-weight:600;");
    nLayout->addWidget(nameLbl);
    nameEdit_ = new QLineEdit("MyPiGame");
    nameEdit_->setFixedHeight(36);
    nLayout->addWidget(nameEdit_);

    auto* locLbl = new QLabel("Location");
    locLbl->setStyleSheet("color:#9aa4b8; font-size:12px; font-weight:600;");
    nLayout->addWidget(locLbl);
    auto* locRow = new QHBoxLayout();
    locRow->setSpacing(8);
    locationEdit_ = new QLineEdit(ProjectManager::DefaultProjectsRoot());
    locationEdit_->setFixedHeight(36);
    auto* browseBtn = new QPushButton("Browse...");
    browseBtn->setObjectName("SecondaryBtn");
    browseBtn->setFixedHeight(36);
    browseBtn->setMinimumWidth(96);
    browseBtn->setCursor(Qt::PointingHandCursor);
    connect(browseBtn, &QPushButton::clicked, this, &ProjectLauncherDialog::OnBrowseLocation);
    locRow->addWidget(locationEdit_, 1);
    locRow->addWidget(browseBtn);
    nLayout->addLayout(locRow);

    previewPathLabel_ = new QLabel();
    previewPathLabel_->setStyleSheet("color:#6f7a90; font-size:11px;");
    nLayout->addWidget(previewPathLabel_);

    errorLabel_ = new QLabel();
    errorLabel_->setStyleSheet("color:#f26b6b; font-size:11px;");
    errorLabel_->setWordWrap(true);
    nLayout->addWidget(errorLabel_);

    nLayout->addStretch(1);

    auto* actionRow = new QHBoxLayout();
    actionRow->addStretch(1);
    auto* cancelNewBtn = new QPushButton("Back");
    cancelNewBtn->setObjectName("SecondaryBtn");
    cancelNewBtn->setFixedHeight(38);
    cancelNewBtn->setMinimumWidth(96);
    cancelNewBtn->setCursor(Qt::PointingHandCursor);
    connect(cancelNewBtn, &QPushButton::clicked, this, &ProjectLauncherDialog::OnShowProjectsPage);
    auto* createBtn = new QPushButton("Create Project");
    createBtn->setObjectName("PrimaryBtn");
    createBtn->setFixedHeight(38);
    createBtn->setMinimumWidth(148);
    createBtn->setCursor(Qt::PointingHandCursor);
    connect(createBtn, &QPushButton::clicked, this, &ProjectLauncherDialog::OnCreateProjectClicked);
    actionRow->addWidget(cancelNewBtn);
    actionRow->addSpacing(8);
    actionRow->addWidget(createBtn);
    nLayout->addLayout(actionRow);

    stack_->addWidget(newPage);

    // Wire events
    connect(navProjectsBtn_, &QPushButton::clicked, this, &ProjectLauncherDialog::OnShowProjectsPage);
    connect(navNewBtn_, &QPushButton::clicked, this, &ProjectLauncherDialog::OnShowNewProjectPage);
    connect(openExistingBtn, &QPushButton::clicked, this, &ProjectLauncherDialog::OnOpenExistingBrowse);
    connect(searchEdit_, &QLineEdit::textChanged, this, &ProjectLauncherDialog::OnSearchTextChanged);
    connect(nameEdit_, &QLineEdit::textChanged, this, &ProjectLauncherDialog::OnUpdatePreviewPath);
    connect(locationEdit_, &QLineEdit::textChanged, this, &ProjectLauncherDialog::OnUpdatePreviewPath);

    SelectTemplateIndex(templates_.empty() ? -1 : 0);
    OnUpdatePreviewPath();
    projects_ = ProjectManager::LoadRecentProjects();
    RebuildProjectList({});
    OnShowProjectsPage();
}

void ProjectLauncherDialog::ApplyTheme() {
    setStyleSheet(
        "QDialog { background: #0c0d0c; }"
        "QFrame#Sidebar { background: #0c0d0c; border-right: 1px solid #222422; }"
        "QFrame#ContentPanel { background: #0c0d0c; }"
        "QWidget#ListHost { background: transparent; }"
        "QFrame#ProjectCard { background: #1a1a1a; border-radius: 9px; }"
        "QFrame#ProjectCard:hover { background: #242424; }"
        "QPushButton#NavBtn {"
        "  background: #1a1a1a; color: #a8b2c4; border: none; border-radius: 7px;"
        "  text-align: left; padding-left: 14px; font-size: 13px; font-weight: 600;"
        "}"
        "QPushButton#NavBtn:hover { background: #262626; color: #f2f5fb; }"
        "QPushButton#NavBtn:checked { background: #3975d6; color: #ffffff; }"
        "QPushButton#PrimaryBtn {"
        "  background: #3975d6; color: #ffffff; border: none; border-radius: 7px;"
        "  font-size: 12px; font-weight: 600; padding: 0 16px;"
        "}"
        "QPushButton#PrimaryBtn:hover { background: #4783e3; }"
        "QPushButton#SecondaryBtn {"
        "  background: #1a1a1a; color: #dbe2ef; border: none; border-radius: 7px;"
        "  font-size: 12px; font-weight: 600; padding: 0 14px;"
        "}"
        "QPushButton#SecondaryBtn:hover { background: #262626; }"
        "QPushButton#CloseBtn {"
        "  background: transparent; color: #8c96aa; border: none; border-radius: 6px; font-size: 18px;"
        "}"
        "QPushButton#CloseBtn:hover { background: #c93c46; color: #ffffff; }"
        "QPushButton#TemplateCard {"
        "  background: #1a1a1a; border: 2px solid #262626; border-radius: 10px; text-align: left;"
        "}"
        "QPushButton#TemplateCard:hover { background: #222222; border: 2px solid #333333; }"
        "QPushButton#TemplateCard:checked { background: #182338; border: 2px solid #3975d6; }"
        "QLineEdit {"
        "  background: #141514; color: #eef2fa; border: none; border-radius: 7px;"
        "  padding: 0 12px; font-size: 12px; selection-background-color: #3975d6;"
        "}"
        "QScrollBar:vertical { background: transparent; width: 7px; }"
        "QScrollBar::handle:vertical { background: #2a2c2a; border-radius: 3px; min-height: 24px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }");
}

void ProjectLauncherDialog::RebuildProjectList(const QString& filterText) {
    while (QLayoutItem* item = projectListLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    const QString needle = filterText.trimmed().toLower();
    int shown = 0;

    for (const ProjectInfo& info : projects_) {
        if (!needle.isEmpty() &&
            !info.name.toLower().contains(needle) &&
            !info.rootDir.toLower().contains(needle) &&
            !info.templateName.toLower().contains(needle)) {
            continue;
        }
        ++shown;

        auto* card = new QFrame();
        card->setObjectName("ProjectCard");
        card->setFixedHeight(78);

        auto* row = new QHBoxLayout(card);
        row->setContentsMargins(16, 12, 16, 12);
        row->setSpacing(14);

        auto* badge = new QLabel(info.name.left(2).toUpper());
        badge->setFixedSize(46, 46);
        badge->setAlignment(Qt::AlignCenter);
        badge->setStyleSheet("background: #212c44; color: #7eb0ff; font-size: 15px; font-weight: 700; border-radius: 9px;");
        row->addWidget(badge);

        auto* col = new QVBoxLayout();
        col->setSpacing(2);
        auto* titleRow = new QHBoxLayout();
        titleRow->setSpacing(8);
        auto* nameLbl = new QLabel(info.name);
        nameLbl->setStyleSheet("color: #f2f5fb; font-size: 14px; font-weight: 700; background: transparent;");
        auto* tplLbl = new QLabel(info.templateName);
        tplLbl->setStyleSheet("color: #7eb0ff; font-size: 10px; font-weight: 600; background: #1c2940; border-radius: 4px; padding: 2px 7px;");
        titleRow->addWidget(nameLbl);
        titleRow->addWidget(tplLbl);
        titleRow->addStretch(1);
        col->addLayout(titleRow);

        auto* pathLbl = new QLabel(info.rootDir);
        pathLbl->setStyleSheet("color: #7c869a; font-size: 11px; background: transparent;");
        col->addWidget(pathLbl);

        const QString last = FormatLastOpened(info.lastOpenedIso);
        if (!last.isEmpty()) {
            auto* dtLbl = new QLabel(last);
            dtLbl->setStyleSheet("color: #5b6476; font-size: 10px; background: transparent;");
            col->addWidget(dtLbl);
        }
        row->addLayout(col, 1);

        auto* folderBtn = new QPushButton("Folder");
        folderBtn->setObjectName("SecondaryBtn");
        folderBtn->setFixedHeight(32);
        folderBtn->setCursor(Qt::PointingHandCursor);
        connect(folderBtn, &QPushButton::clicked, this, [info]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(info.rootDir));
        });
        row->addWidget(folderBtn);

        auto* openBtn = new QPushButton("Open");
        openBtn->setObjectName("PrimaryBtn");
        openBtn->setFixedHeight(32);
        openBtn->setMinimumWidth(82);
        openBtn->setCursor(Qt::PointingHandCursor);
        connect(openBtn, &QPushButton::clicked, this, [this, info]() {
            AcceptWithProject(info);
        });
        row->addWidget(openBtn);

        projectListLayout_->addWidget(card);
    }

    if (shown == 0) {
        auto* emptyBox = new QVBoxLayout();
        emptyBox->setContentsMargins(0, 60, 0, 0);
        emptyBox->setSpacing(12);
        auto* msg = new QLabel(projects_.empty()
            ? "No projects yet. Create your first Pi Engine project to begin."
            : "No matching projects found.");
        msg->setAlignment(Qt::AlignCenter);
        msg->setStyleSheet("color: #7c869a; font-size: 13px;");
        emptyBox->addWidget(msg);
        if (projects_.empty()) {
            auto* btn = new QPushButton("Create New Project");
            btn->setObjectName("PrimaryBtn");
            btn->setFixedHeight(36);
            btn->setFixedWidth(180);
            btn->setCursor(Qt::PointingHandCursor);
            connect(btn, &QPushButton::clicked, this, &ProjectLauncherDialog::OnShowNewProjectPage);
            auto* centerRow = new QHBoxLayout();
            centerRow->addStretch(1);
            centerRow->addWidget(btn);
            centerRow->addStretch(1);
            emptyBox->addLayout(centerRow);
        }
        auto* wrap = new QWidget();
        wrap->setLayout(emptyBox);
        projectListLayout_->addWidget(wrap);
    }

    projectListLayout_->addStretch(1);
}

void ProjectLauncherDialog::SelectTemplateIndex(int idx) {
    selectedTemplateIdx_ = idx;
    for (int i = 0; i < static_cast<int>(templateCards_.size()); ++i) {
        templateCards_[i]->setChecked(i == idx);
    }
}

void ProjectLauncherDialog::AcceptWithProject(const ProjectInfo& info) {
    selectedProject_ = info;
    ProjectManager::RegisterRecentProject(info);
    accept();
}

void ProjectLauncherDialog::OnShowProjectsPage() {
    navProjectsBtn_->setChecked(true);
    navNewBtn_->setChecked(false);
    stack_->setCurrentIndex(0);
}

void ProjectLauncherDialog::OnShowNewProjectPage() {
    navProjectsBtn_->setChecked(false);
    navNewBtn_->setChecked(true);
    errorLabel_->clear();
    stack_->setCurrentIndex(1);
    nameEdit_->setFocus();
    nameEdit_->selectAll();
}

void ProjectLauncherDialog::OnOpenExistingBrowse() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Open Pi Engine Project or Scene",
        ProjectManager::DefaultProjectsRoot(),
        "Pi Engine Project / Scene (*.piproj *.piscene);;All Files (*)");
    if (path.isEmpty()) return;

    ProjectInfo info;
    QString err;
    if (path.endsWith(".piproj", Qt::CaseInsensitive)) {
        if (!ProjectManager::LoadProjectManifest(path, info, err)) {
            OnShowNewProjectPage();
            errorLabel_->setText(err);
            return;
        }
        AcceptWithProject(info);
        return;
    }

    const QFileInfo fi(path);
    info.name = fi.completeBaseName();
    info.rootDir = QDir::cleanPath(fi.absolutePath());
    info.projectFilePath = QDir(info.rootDir).filePath("project.piproj");
    info.startupScene = QDir::cleanPath(fi.absoluteFilePath());
    info.templateName = "Existing Scene";
    AcceptWithProject(info);
}

void ProjectLauncherDialog::OnBrowseLocation() {
    const QString dir = QFileDialog::getExistingDirectory(
        this, "Select Projects Folder", locationEdit_->text().trimmed());
    if (!dir.isEmpty()) {
        locationEdit_->setText(QDir::cleanPath(QDir::fromNativeSeparators(dir)));
    }
}

void ProjectLauncherDialog::OnCreateProjectClicked() {
    errorLabel_->clear();
    ProjectTemplateInfo tpl;
    if (selectedTemplateIdx_ >= 0 && selectedTemplateIdx_ < static_cast<int>(templates_.size())) {
        tpl = templates_[static_cast<size_t>(selectedTemplateIdx_)];
    } else {
        tpl.id = "blank";
        tpl.name = "Blank Project";
        tpl.description = "Clean default scene (no external template required).";
    }
    ProjectInfo created;
    QString err;
    if (!ProjectManager::CreateProject(nameEdit_->text(), locationEdit_->text(), tpl, created, err)) {
        errorLabel_->setText(err);
        return;
    }
    AcceptWithProject(created);
}

void ProjectLauncherDialog::OnSearchTextChanged(const QString& text) {
    RebuildProjectList(text);
}

void ProjectLauncherDialog::OnUpdatePreviewPath() {
    const QString name = nameEdit_->text().trimmed();
    const QString loc = QDir::cleanPath(QDir::fromNativeSeparators(locationEdit_->text().trimmed()));
    if (name.isEmpty() || loc.isEmpty()) {
        previewPathLabel_->clear();
        return;
    }
    previewPathLabel_->setText("Will create: " + QDir(loc).filePath(name));
}

void ProjectLauncherDialog::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && event->position().y() < 48.0) {
        dragging_ = true;
        dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
        event->accept();
        return;
    }
    QDialog::mousePressEvent(event);
}

void ProjectLauncherDialog::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_ && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - dragOffset_);
        event->accept();
        return;
    }
    QDialog::mouseMoveEvent(event);
}

void ProjectLauncherDialog::mouseReleaseEvent(QMouseEvent* event) {
    dragging_ = false;
    QDialog::mouseReleaseEvent(event);
}

} // namespace Pi
