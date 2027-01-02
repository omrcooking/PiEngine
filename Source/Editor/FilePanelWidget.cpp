#include "Editor/FilePanelWidget.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/ProjectManager.hpp"
#include "Core/Blueprint.hpp"
#include "Core/DataToolkit.hpp"
#include "Core/Logger.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/SqliteDb.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace Pi {

namespace {

QIcon MakeBadgeIcon(const QColor& bg, const QString& badge, bool folder = false) {
    static QHash<QString, QIcon> sCache;
    const QString key = QString("%1_%2_%3").arg(bg.name()).arg(badge).arg(folder ? 1 : 0);
    if (auto it = sCache.constFind(key); it != sCache.constEnd()) {
        return it.value();
    }

    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (folder) {
        return MaterialIcons::Get("folder", QColor("#4F86D8"), 48);
    } else {
        const char* glyph = "description";
        if (badge == "SCN")       glyph = "public";
        else if (badge == "BP")   glyph = "account_tree";
        else if (badge == "ANIM") glyph = "movie";
        else if (badge == "MAT")  glyph = "palette";
        else if (badge == "LUA" || badge == "MUSS") glyph = "code";
        else if (badge == "ZIP")  glyph = "folder_zip";
        else if (badge == "UASSET") glyph = "extension";
        else if (badge == "PREF") glyph = "view_in_ar";
        else if (badge == "OBJ" || badge == "FBX" || badge == "GLB" || badge == "GLTF" || badge == "USD" || badge == "ABC" || badge == "DRC") glyph = "view_in_ar";
        else if (badge == "WAV" || badge == "MP3" || badge == "OGG" || badge == "FLAC") glyph = "audiotrack";
        else if (badge == "PNG" || badge == "JPG" || badge == "JPEG" || badge == "BMP" || badge == "TGA" || badge == "WEBP") glyph = "insert_photo";
        else if (badge == "PROJ") glyph = "folder_open";
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#1a1a1a"));
        p.drawRoundedRect(QRectF(6, 6, 52, 52), 10, 10);
        const QPixmap gPm = MaterialIcons::Pixmap(glyph, bg.lighter(115), 26);
        p.drawPixmap(QRect(19, 11, 26, 26), gPm);
        QFont f = p.font();
        f.setPixelSize(10);
        f.setBold(true);
        p.setFont(f);
        p.setPen(bg.lighter(135));
        p.drawText(QRectF(6, 39, 52, 16), Qt::AlignCenter, badge);
    }
    QIcon ic(pm);
    sCache.insert(key, ic);
    return ic;
}

bool IsModelExt(const QString& ext) {
    return ext == "obj" || ext == "fbx" || ext == "glb" || ext == "gltf" || ext == "abc" ||
           ext == "uasset" || ext == "usd" || ext == "usda" || ext == "usdc" || ext == "usdz" || ext == "drc";
}
bool IsArchiveExt(const QString& ext) {
    return ext == "zip";
}
bool IsAudioExt(const QString& ext) {
    return ext == "wav" || ext == "mp3" || ext == "ogg" || ext == "flac";
}
bool IsImageExt(const QString& ext) {
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "tga" || ext == "webp";
}

class DraggableFileListWidget : public QListWidget {
public:
    using QListWidget::QListWidget;
protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        auto* md = new QMimeData();
        QList<QUrl> urls;
        for (QListWidgetItem* item : items) {
            if (!item) continue;
            const QString p = item->data(Qt::UserRole).toString();
            if (!p.isEmpty()) urls.push_back(QUrl::fromLocalFile(p));
        }
        md->setUrls(urls);
        return md;
    }
};

} // namespace

FilePanelWidget::FilePanelWidget(QWidget* parent)
    : QWidget(parent) {
    setAcceptDrops(true);
    ApplyTheme();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 5, 6, 6);
    root->setSpacing(5);

    // Top Navigation & Actions Bar
    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);

    backBtn_ = new QPushButton();
    backBtn_->setIcon(MaterialIcons::Get("arrow_back", QColor("#e4e7ec"), 16));
    backBtn_->setIconSize(QSize(16, 16));
    backBtn_->setFixedSize(28, 26);
    backBtn_->setToolTip("Back");
    upBtn_ = new QPushButton();
    upBtn_->setIcon(MaterialIcons::Get("arrow_upward", QColor("#e4e7ec"), 16));
    upBtn_->setIconSize(QSize(16, 16));
    upBtn_->setFixedSize(28, 26);
    upBtn_->setToolTip("Parent Folder");

    auto* bcWidget = new QWidget();
    breadcrumbLayout_ = new QHBoxLayout(bcWidget);
    breadcrumbLayout_->setContentsMargins(2, 0, 2, 0);
    breadcrumbLayout_->setSpacing(2);

    searchEdit_ = new QLineEdit();
    searchEdit_->setPlaceholderText("Search files...");
    searchEdit_->setFixedWidth(180);
    searchEdit_->setFixedHeight(26);

    filterCombo_ = new QComboBox();
    filterCombo_->addItems({"All", "Scenes", "Prefabs", "Animations", "Materials", "Blueprints", "Scripts", "Models", "Textures", "Audio"});
    filterCombo_->setFixedHeight(26);

    viewToggleBtn_ = new QPushButton("List");
    viewToggleBtn_->setIcon(MaterialIcons::Get("view_list", QColor("#e4e7ec"), 15));
    viewToggleBtn_->setIconSize(QSize(15, 15));
    viewToggleBtn_->setFixedHeight(26);

    addBtn_ = new QPushButton("Add");
    addBtn_->setIcon(MaterialIcons::Get("add", QColor("#ffffff"), 15));
    addBtn_->setIconSize(QSize(15, 15));
    addBtn_->setObjectName("AccentBtn");
    addBtn_->setFixedHeight(26);

    bar->addWidget(backBtn_);
    bar->addWidget(upBtn_);
    bar->addWidget(bcWidget, 1);
    bar->addWidget(searchEdit_);
    bar->addWidget(filterCombo_);
    bar->addWidget(viewToggleBtn_);
    bar->addWidget(addBtn_);
    root->addLayout(bar);

    // Split: Folder Tree | File Grid/List
    auto* split = new QSplitter(Qt::Horizontal);

    folderTree_ = new QTreeWidget();
    folderTree_->setHeaderHidden(true);
    folderTree_->setMinimumWidth(160);
    folderTree_->setMaximumWidth(280);
    split->addWidget(folderTree_);

    fileList_ = new DraggableFileListWidget();
    fileList_->setDragEnabled(true);
    fileList_->setDragDropMode(QAbstractItemView::DragOnly);
    fileList_->setViewMode(QListView::IconMode);
    fileList_->setResizeMode(QListView::Adjust);
    fileList_->setMovement(QListView::Static);
    fileList_->setIconSize(QSize(56, 56));
    fileList_->setGridSize(QSize(96, 86));
    fileList_->setWordWrap(true);
    fileList_->setSpacing(4);
    fileList_->setUniformItemSizes(false);
    fileList_->setContextMenuPolicy(Qt::CustomContextMenu);
    split->addWidget(fileList_);
    split->setSizes({190, 760});
    root->addWidget(split, 1);

    connect(backBtn_, &QPushButton::clicked, this, &FilePanelWidget::OnBack);
    connect(upBtn_, &QPushButton::clicked, this, &FilePanelWidget::OnUp);
    connect(folderTree_, &QTreeWidget::itemSelectionChanged, this, &FilePanelWidget::OnFolderTreeSelected);
    connect(fileList_, &QListWidget::itemDoubleClicked, this, &FilePanelWidget::OnItemDoubleClicked);
    connect(fileList_, &QListWidget::customContextMenuRequested, this, &FilePanelWidget::OnContextMenu);
    connect(searchEdit_, &QLineEdit::textChanged, this, &FilePanelWidget::OnSearchOrFilterChanged);
    connect(filterCombo_, &QComboBox::currentIndexChanged, this, &FilePanelWidget::OnSearchOrFilterChanged);
    connect(viewToggleBtn_, &QPushButton::clicked, this, &FilePanelWidget::OnToggleViewMode);
    connect(addBtn_, &QPushButton::clicked, this, &FilePanelWidget::OnShowAddMenu);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString&) {
        thumbCache_.clear();
        RebuildFileList();
    });

    auto* scRename = new QShortcut(QKeySequence(Qt::Key_F2), fileList_);
    scRename->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scRename, &QShortcut::activated, this, &FilePanelWidget::OnRenameSelected);
    auto* scDelete = new QShortcut(QKeySequence(Qt::Key_Delete), fileList_);
    scDelete->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scDelete, &QShortcut::activated, this, &FilePanelWidget::OnDeleteSelected);
    auto* scDup = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_D), fileList_);
    scDup->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scDup, &QShortcut::activated, this, &FilePanelWidget::OnDuplicateSelected);
}

void FilePanelWidget::ApplyTheme() {
    setStyleSheet(
        "QWidget { background:#0c0d0c; color:#DCE2EE; font-family:'Inter','Segoe UI'; font-size:12px; }"
        "QPushButton { background:#1a1a1a; color:#DCE2EE; border:none; border-radius:5px; padding:3px 9px; font-weight:600; }"
        "QPushButton:hover { background:#262626; }"
        "QPushButton#AccentBtn { background:#3975D6; color:#FFFFFF; padding:3px 12px; }"
        "QPushButton#AccentBtn:hover { background:#4985E6; }"
        "QPushButton#CrumbBtn { background:transparent; color:#9BA8C0; padding:2px 6px; font-weight:500; }"
        "QPushButton#CrumbBtn:hover { background:#1a1a1a; color:#FFFFFF; }"
        "QLineEdit, QComboBox { background:#121312; color:#E4E9F4; border:1px solid #222422; border-radius:5px; padding:0 6px; }"
        "QTreeWidget, QListWidget { background:#0c0d0c; border:1px solid #222422; border-radius:6px; }"
        "QTreeWidget::item:selected, QListWidget::item:selected { background:#3975D6; color:#FFFFFF; border-radius:5px; }"
        "QTreeWidget::item:hover, QListWidget::item:hover { background:#1a1a1a; border-radius:5px; }"
        "QScrollBar:vertical { background:transparent; width:7px; }"
        "QScrollBar::handle:vertical { background:#262826; border-radius:3px; min-height:22px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }");
}

void FilePanelWidget::SetRootDirectory(const QString& rootDir) {
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(rootDir));
    if (clean.isEmpty() || !QDir(clean).exists()) return;
    if (rootDir_.compare(clean, Qt::CaseInsensitive) == 0 && !currentDir_.isEmpty()) return;

    rootDir_ = clean;
    backHistory_.clear();
    thumbCache_.clear();
    currentDir_ = clean;
    RebuildFolderTree();
    NavigateTo(clean, false);
    Refresh(); // Ensure Intermediate/AssetIndex.db (SQLite + xxHash64) is built on project open.
}

void FilePanelWidget::NavigateTo(const QString& dirPath, bool recordHistory) {
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(dirPath));
    if (clean.isEmpty() || !QDir(clean).exists()) return;
    if (recordHistory && !currentDir_.isEmpty() && currentDir_.compare(clean, Qt::CaseInsensitive) != 0) {
        backHistory_.push_back(currentDir_);
        if (backHistory_.size() > 32) backHistory_.removeFirst();
    }
    currentDir_ = clean;
    WatchDirectory(clean);
    RebuildBreadcrumbs();
    RebuildFileList();
    backBtn_->setEnabled(!backHistory_.isEmpty());
    upBtn_->setEnabled(clean.compare(rootDir_, Qt::CaseInsensitive) != 0);
}

void FilePanelWidget::Refresh() {
    thumbCache_.clear();
    RebuildFolderTree();
    RebuildBreadcrumbs();
    RebuildFileList();

    // Update persistent SQLite asset index (<project>/Intermediate/AssetIndex.db) with xxHash64 fingerprints.
    if (!rootDir_.isEmpty() && QDir(rootDir_).exists()) {
        const QString interDir = QDir(rootDir_).filePath("Intermediate");
        QDir().mkpath(interDir);
        const QString dbPath = QDir(interDir).filePath("AssetIndex.db");
        SqliteDb db;
        if (db.Open(dbPath.toStdString()) && db.EnsureAssetTable()) {
            QDir baseDir(rootDir_);
            QDirIterator it(rootDir_, QDir::Files, QDirIterator::Subdirectories);
            int indexed = 0;
            while (it.hasNext()) {
                it.next();
                const QFileInfo fi = it.fileInfo();
                const QString rel = QDir::fromNativeSeparators(baseDir.relativeFilePath(fi.absoluteFilePath()));
                if (rel.startsWith("Intermediate/") || rel.startsWith("Compiled/") || rel.startsWith(".")) continue;
                const std::string relStr = rel.toStdString();
                const std::string kindStr = fi.suffix().toLower().toStdString();
                const std::string fp = relStr + "|" + std::to_string(fi.size()) + "|" + std::to_string(fi.lastModified().toMSecsSinceEpoch());
                const uint64_t h = DataToolkit::HashString64(fp, 0x5069456E67696E65ULL);
                if (db.UpsertAsset(relStr, relStr, kindStr, fi.size(), h)) {
                    ++indexed;
                }
            }
            if (indexed > 0) {
                Logger::Instance().Info(
                    "[AssetIndex] Indexed " + std::to_string(indexed) + " project assets into Intermediate/AssetIndex.db (SQLite + xxHash64).");
            }
        }
    }
}

void FilePanelWidget::WatchDirectory(const QString& dirPath) {
    const QStringList old = watcher_.directories();
    if (!old.isEmpty()) watcher_.removePaths(old);
    if (QDir(dirPath).exists()) watcher_.addPath(dirPath);
}

void FilePanelWidget::RebuildFolderTree() {
    folderTree_->clear();
    if (rootDir_.isEmpty() || !QDir(rootDir_).exists()) return;
    auto* rootItem = new QTreeWidgetItem(folderTree_, QStringList{QFileInfo(rootDir_).fileName()});
    rootItem->setData(0, Qt::UserRole, rootDir_);
    rootItem->setIcon(0, MakeBadgeIcon(QColor("#4F86D8"), "", true));
    AddFolderChildren(rootItem, rootDir_);
    rootItem->setExpanded(true);
}

void FilePanelWidget::AddFolderChildren(QTreeWidgetItem* parentItem, const QString& dirPath) {
    QDir dir(dirPath);
    for (const QFileInfo& fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (fi.fileName().startsWith('.')) continue;
        auto* child = new QTreeWidgetItem(parentItem, QStringList{fi.fileName()});
        child->setData(0, Qt::UserRole, QDir::cleanPath(fi.absoluteFilePath()));
        child->setIcon(0, MakeBadgeIcon(QColor("#4F86D8"), "", true));
        AddFolderChildren(child, fi.absoluteFilePath());
    }
}

void FilePanelWidget::RebuildBreadcrumbs() {
    while (QLayoutItem* it = breadcrumbLayout_->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    if (rootDir_.isEmpty() || currentDir_.isEmpty()) return;

    const QString rootName = QFileInfo(rootDir_).fileName();
    auto addCrumb = [&](const QString& label, const QString& path) {
        auto* btn = new QPushButton(label);
        btn->setObjectName("CrumbBtn");
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, path]() { NavigateTo(path, true); });
        breadcrumbLayout_->addWidget(btn);
    };

    addCrumb(rootName, rootDir_);
    const QString rel = QDir(rootDir_).relativeFilePath(currentDir_);
    if (rel != "." && !rel.startsWith("..")) {
        QString accum = rootDir_;
        for (const QString& part : rel.split('/', Qt::SkipEmptyParts)) {
            auto* sep = new QLabel(QString::fromUtf8("\xE2\x80\xBA"));
            sep->setStyleSheet("color:#55627A;");
            breadcrumbLayout_->addWidget(sep);
            accum = QDir::cleanPath(accum + "/" + part);
            addCrumb(part, accum);
        }
    }
    breadcrumbLayout_->addStretch(1);
}

QIcon FilePanelWidget::IconForFile(const QString& fullPath, bool isDir) {
    if (isDir) return MakeBadgeIcon(QColor("#4F86D8"), "", true);
    const QString ext = QFileInfo(fullPath).suffix().toLower();
    if (IsImageExt(ext)) {
        if (thumbCache_.contains(fullPath)) return thumbCache_.value(fullPath);
        QPixmap pm(fullPath);
        if (!pm.isNull()) {
            QIcon ic(pm.scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            thumbCache_.insert(fullPath, ic);
            return ic;
        }
        return MakeBadgeIcon(QColor("#2F9E78"), ext.toUpper());
    }
    if (ext == "piblueprint") return MakeBadgeIcon(QColor("#3975D6"), "BP");
    if (ext == "piscene")     return MakeBadgeIcon(QColor("#D96B2B"), "SCN");
    if (ext == "piprefab")    return MakeBadgeIcon(QColor("#3B9C86"), "PREF");
    if (ext == "pianim")      return MakeBadgeIcon(QColor("#D1548E"), "ANIM");
    if (ext == "pimat")       return MakeBadgeIcon(QColor("#7B5CE6"), "MAT");
    if (ext == "lua")         return MakeBadgeIcon(QColor("#4E6EF2"), "LUA");
    if (ext == "muss")        return MakeBadgeIcon(QColor("#C88A2B"), "MUSS");
    if (IsArchiveExt(ext))      return MakeBadgeIcon(QColor("#D4882A"), "ZIP");
    if (ext == "uasset")        return MakeBadgeIcon(QColor("#3975D6"), "UASSET");
    if (IsModelExt(ext))        return MakeBadgeIcon(QColor("#2A9D8F"), ext.toUpper().left(4));
    if (IsAudioExt(ext))      return MakeBadgeIcon(QColor("#8E5CD6"), ext.toUpper().left(4));
    if (ext == "piproj")      return MakeBadgeIcon(QColor("#E04F5F"), "PROJ");
    if (ext == "json")        return MakeBadgeIcon(QColor("#5C6B84"), "JSON");
    return MakeBadgeIcon(QColor("#4B5568"), ext.isEmpty() ? "FILE" : ext.toUpper().left(4));
}

bool FilePanelWidget::MatchesFilter(const QString& fileName) const {
    const QString needle = searchEdit_->text().trimmed().toLower();
    if (!needle.isEmpty() && !fileName.toLower().contains(needle)) return false;

    const int f = filterCombo_->currentIndex();
    if (f == 0) return true;
    const QString ext = QFileInfo(fileName).suffix().toLower();
    if (f == 1) return ext == "piscene";
    if (f == 2) return ext == "piprefab";
    if (f == 3) return ext == "pianim";
    if (f == 4) return ext == "pimat";
    if (f == 5) return ext == "piblueprint";
    if (f == 6) return ext == "lua" || ext == "muss";
    if (f == 7) return IsModelExt(ext) || IsArchiveExt(ext);
    if (f == 8) return IsImageExt(ext);
    if (f == 9) return IsAudioExt(ext);
    return true;
}

void FilePanelWidget::RebuildFileList() {
    fileList_->clear();
    if (currentDir_.isEmpty() || !QDir(currentDir_).exists()) return;
    QDir dir(currentDir_);

    // Folders first
    if (searchEdit_->text().trimmed().isEmpty() && filterCombo_->currentIndex() == 0) {
        for (const QFileInfo& fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (fi.fileName().startsWith('.')) continue;
            auto* it = new QListWidgetItem(IconForFile(fi.absoluteFilePath(), true), fi.fileName(), fileList_);
            it->setData(Qt::UserRole, QDir::cleanPath(fi.absoluteFilePath()));
            it->setData(Qt::UserRole + 1, true);
            it->setToolTip(fi.absoluteFilePath());
        }
    }

    // Files
    for (const QFileInfo& fi : dir.entryInfoList(QDir::Files, QDir::Name)) {
        if (!MatchesFilter(fi.fileName())) continue;
        auto* it = new QListWidgetItem(IconForFile(fi.absoluteFilePath(), false), fi.fileName(), fileList_);
        it->setData(Qt::UserRole, QDir::cleanPath(fi.absoluteFilePath()));
        it->setData(Qt::UserRole + 1, false);
        it->setToolTip(QString("%1 (%2 KB)").arg(fi.fileName()).arg((fi.size() + 1023) / 1024));
    }
}

QString FilePanelWidget::SelectedFilePath() const {
    auto* it = fileList_->currentItem();
    return it ? it->data(Qt::UserRole).toString() : QString();
}

void FilePanelWidget::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void FilePanelWidget::dropEvent(QDropEvent* e) {
    if (currentDir_.isEmpty()) return;
    for (const QUrl& url : e->mimeData()->urls()) {
        const QString src = url.toLocalFile();
        if (src.isEmpty() || !QFileInfo::exists(src)) continue;
        const QString dst = QDir(currentDir_).filePath(QFileInfo(src).fileName());
        if (QFile::exists(dst)) continue;
        QFile::copy(src, dst);
    }
    Refresh();
    e->acceptProposedAction();
}

void FilePanelWidget::OnBack() {
    if (backHistory_.isEmpty()) return;
    const QString prev = backHistory_.takeLast();
    NavigateTo(prev, false);
}

void FilePanelWidget::OnUp() {
    if (currentDir_.isEmpty() || currentDir_.compare(rootDir_, Qt::CaseInsensitive) == 0) return;
    QDir d(currentDir_);
    if (d.cdUp()) NavigateTo(d.absolutePath(), true);
}

void FilePanelWidget::OnFolderTreeSelected() {
    auto* it = folderTree_->currentItem();
    if (!it) return;
    const QString path = it->data(0, Qt::UserRole).toString();
    if (!path.isEmpty() && path.compare(currentDir_, Qt::CaseInsensitive) != 0) {
        NavigateTo(path, true);
    }
}

void FilePanelWidget::OnItemDoubleClicked(QListWidgetItem* item) {
    if (!item) return;
    const QString path = item->data(Qt::UserRole).toString();
    const bool isDir = item->data(Qt::UserRole + 1).toBool();
    if (isDir) { NavigateTo(path, true); return; }

    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "piscene") emit openSceneRequested(path);
    else if (ext == "piprefab") emit openPrefabRequested(path);
    else if (ext == "pianim") emit openAnimationRequested(path);
    else if (ext == "pimat") emit applyMaterialRequested(path);
    else if (ext == "piblueprint") emit openBlueprintRequested(path);
    else if (ext == "lua" || ext == "muss") emit openScriptRequested(path);
    else if (IsModelExt(ext) || IsArchiveExt(ext)) emit spawnModelRequested(path);
    else if (IsImageExt(ext)) emit applyTextureRequested(path);
    else if (IsAudioExt(ext)) emit attachAudioRequested(path);
    else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void FilePanelWidget::OnContextMenu(const QPoint& pos) {
    QMenu menu(this);
    auto* item = fileList_->itemAt(pos);
    if (item) {
        const QString path = item->data(Qt::UserRole).toString();
        const bool isDir = item->data(Qt::UserRole + 1).toBool();
        const QString ext = QFileInfo(path).suffix().toLower();

        connect(menu.addAction(isDir ? "Open Folder" : "Open / Edit"), &QAction::triggered, this, [this, path, isDir, ext]() {
            if (isDir) { NavigateTo(path, true); return; }
            if (ext == "piscene") emit openSceneRequested(path);
            else if (ext == "piprefab") emit openPrefabRequested(path);
            else if (ext == "pianim") emit openAnimationRequested(path);
            else if (ext == "pimat") emit applyMaterialRequested(path);
            else if (ext == "piblueprint") emit openBlueprintRequested(path);
            else if (ext == "lua" || ext == "muss") emit openScriptRequested(path);
            else if (IsModelExt(ext) || IsArchiveExt(ext)) emit spawnModelRequested(path);
            else if (IsImageExt(ext)) emit applyTextureRequested(path);
            else if (IsAudioExt(ext)) emit attachAudioRequested(path);
            else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        if (!isDir) {
            if (IsArchiveExt(ext)) {
                connect(menu.addAction("Extract & Import 3D Model"), &QAction::triggered, this, [this, path]() { emit spawnModelRequested(path); });
            } else if (IsModelExt(ext)) {
                connect(menu.addAction("Spawn in Scene"), &QAction::triggered, this, [this, path]() { emit spawnModelRequested(path); });
            } else if (ext == "piprefab") {
                connect(menu.addAction("Spawn Prefab in Scene"), &QAction::triggered, this, [this, path]() { emit openPrefabRequested(path); });
            } else if (ext == "pianim") {
                connect(menu.addAction("Open in Timeline"), &QAction::triggered, this, [this, path]() { emit openAnimationRequested(path); });
            } else if (ext == "pimat") {
                connect(menu.addAction("Preview / Edit Material..."), &QAction::triggered, this, [this, path]() { emit previewMaterialRequested(path); });
                connect(menu.addAction("Apply Material to Selected"), &QAction::triggered, this, [this, path]() { emit applyMaterialRequested(path); });
            } else if (ext == "piblueprint" || ext == "lua" || ext == "muss") {
                connect(menu.addAction("Attach to Selected Entity"), &QAction::triggered, this, [this, path]() { emit attachScriptOrBlueprintRequested(path); });
            } else if (IsImageExt(ext)) {
                connect(menu.addAction("Apply Texture to Selected"), &QAction::triggered, this, [this, path]() { emit applyTextureRequested(path); });
            } else if (IsAudioExt(ext)) {
                connect(menu.addAction("Attach Audio to Selected"), &QAction::triggered, this, [this, path]() { emit attachAudioRequested(path); });
            }
        }
        menu.addSeparator();
        connect(menu.addAction("Rename (F2)"), &QAction::triggered, this, &FilePanelWidget::OnRenameSelected);
        if (!isDir) connect(menu.addAction("Duplicate (Ctrl+D)"), &QAction::triggered, this, &FilePanelWidget::OnDuplicateSelected);
        connect(menu.addAction("Delete (Del)"), &QAction::triggered, this, &FilePanelWidget::OnDeleteSelected);
        menu.addSeparator();
        connect(menu.addAction("Copy Path"), &QAction::triggered, this, &FilePanelWidget::OnCopySelectedPath);
        connect(menu.addAction("Reveal in Explorer"), &QAction::triggered, this, &FilePanelWidget::OnRevealSelected);
    } else {
        connect(menu.addAction("New Folder..."), &QAction::triggered, this, &FilePanelWidget::OnNewFolder);
        connect(menu.addAction("New Blueprint (.piblueprint)..."), &QAction::triggered, this, &FilePanelWidget::OnNewBlueprint);
        connect(menu.addAction("New Lua Script (.lua)..."), &QAction::triggered, this, &FilePanelWidget::OnNewLuaScript);
        connect(menu.addAction("New Muss Script (.muss)..."), &QAction::triggered, this, &FilePanelWidget::OnNewMussScript);
        connect(menu.addAction("New Scene (.piscene)..."), &QAction::triggered, this, &FilePanelWidget::OnNewScene);
        menu.addSeparator();
        connect(menu.addAction("Import Asset..."), &QAction::triggered, this, &FilePanelWidget::OnImportAsset);
        connect(menu.addAction("Refresh"), &QAction::triggered, this, &FilePanelWidget::Refresh);
    }
    menu.exec(fileList_->viewport()->mapToGlobal(pos));
}

void FilePanelWidget::OnSearchOrFilterChanged() { RebuildFileList(); }

void FilePanelWidget::OnToggleViewMode() {
    gridMode_ = !gridMode_;
    if (gridMode_) {
        fileList_->setViewMode(QListView::IconMode);
        fileList_->setIconSize(QSize(56, 56));
        fileList_->setGridSize(QSize(96, 86));
        viewToggleBtn_->setText("List");
        viewToggleBtn_->setIcon(MaterialIcons::Get("view_list", QColor("#e4e7ec"), 15));
    } else {
        fileList_->setViewMode(QListView::ListMode);
        fileList_->setIconSize(QSize(22, 22));
        fileList_->setGridSize(QSize());
        viewToggleBtn_->setText("Grid");
        viewToggleBtn_->setIcon(MaterialIcons::Get("grid_view", QColor("#e4e7ec"), 15));
    }
}

void FilePanelWidget::OnShowAddMenu() {
    QMenu m(this);
    connect(m.addAction("New Folder..."), &QAction::triggered, this, &FilePanelWidget::OnNewFolder);
    connect(m.addAction("New Blueprint (.piblueprint)..."), &QAction::triggered, this, &FilePanelWidget::OnNewBlueprint);
    connect(m.addAction("New Material (.pimat)..."), &QAction::triggered, this, &FilePanelWidget::OnNewMaterial);
    connect(m.addAction("New Lua Script (.lua)..."), &QAction::triggered, this, &FilePanelWidget::OnNewLuaScript);
    connect(m.addAction("New Muss Script (.muss)..."), &QAction::triggered, this, &FilePanelWidget::OnNewMussScript);
    connect(m.addAction("New Scene (.piscene)..."), &QAction::triggered, this, &FilePanelWidget::OnNewScene);
    m.addSeparator();
    connect(m.addAction("Import Asset..."), &QAction::triggered, this, &FilePanelWidget::OnImportAsset);
    m.exec(addBtn_->mapToGlobal(QPoint(0, addBtn_->height())));
}

void FilePanelWidget::OnNewFolder() {
    if (currentDir_.isEmpty()) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, "New Folder", "Folder name:", QLineEdit::Normal, "NewFolder", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    QDir(currentDir_).mkdir(name);
    Refresh();
}

void FilePanelWidget::OnNewBlueprint() {
    if (currentDir_.isEmpty()) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Blueprint", "Blueprint name:", QLineEdit::Normal, "NewBlueprint", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!name.endsWith(".piblueprint", Qt::CaseInsensitive)) name += ".piblueprint";
    const QString path = QDir::cleanPath(QDir(currentDir_).filePath(name));
    const QString baseName = QFileInfo(path).completeBaseName();
    BlueprintGraph bp;
    std::string err;
    const QString tplPath = ProjectManager::StarterTemplatePath("Blueprints/starter.piblueprint");
    if (!tplPath.isEmpty() && bp.LoadFromFileOrPak(tplPath.toStdString(), err)) {
        bp.name = baseName.toStdString();
    } else {
        bp = BlueprintGraph::CreateStarterGraph(baseName.toStdString());
    }
    if (!bp.SaveToFile(path.toStdString(), err)) {
        QMessageBox::warning(this, "New Blueprint", QString::fromStdString(err));
        return;
    }
    Refresh();
    emit fileCreated(path);
    emit openBlueprintRequested(path);
}

void FilePanelWidget::OnNewLuaScript() {
    if (currentDir_.isEmpty()) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Lua Script", "Script name:", QLineEdit::Normal, "new_script", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!name.endsWith(".lua", Qt::CaseInsensitive)) name += ".lua";
    const QString path = QDir::cleanPath(QDir(currentDir_).filePath(name));
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString tplPath = ProjectManager::StarterTemplatePath("Scripts/starter.lua");
        const QString body = ProjectManager::LoadScriptTemplateFile(tplPath, QFileInfo(path).completeBaseName());
        f.write(body.toUtf8());
        f.close();
        Refresh();
        emit fileCreated(path);
        emit openScriptRequested(path);
    }
}

void FilePanelWidget::OnNewMussScript() {
    if (currentDir_.isEmpty()) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Muss Script", "Script name:", QLineEdit::Normal, "new_script", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!name.endsWith(".muss", Qt::CaseInsensitive)) name += ".muss";
    const QString path = QDir::cleanPath(QDir(currentDir_).filePath(name));
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString tplPath = ProjectManager::StarterTemplatePath("Scripts/starter.muss");
        const QString body = ProjectManager::LoadScriptTemplateFile(tplPath, QFileInfo(path).completeBaseName());
        f.write(body.toUtf8());
        f.close();
        Refresh();
        emit fileCreated(path);
        emit openScriptRequested(path);
    }
}

void FilePanelWidget::OnNewMaterial() {
    if (currentDir_.isEmpty()) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Material", "Material name:", QLineEdit::Normal, "NewMaterial", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!name.endsWith(".pimat", Qt::CaseInsensitive)) name += ".pimat";
    const QString path = QDir::cleanPath(QDir(currentDir_).filePath(name));
    std::string err;
    if (!MaterialAsset::SaveToFile(MaterialAsset::CreateDefaultMaterial(), path.toStdString(), err)) {
        QMessageBox::warning(this, "New Material", QString::fromStdString(err));
        return;
    }
    Refresh();
    emit fileCreated(path);
}

void FilePanelWidget::OnNewScene() {
    if (currentDir_.isEmpty()) return;
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Scene", "Scene name:", QLineEdit::Normal, "NewScene", &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!name.endsWith(".piscene", Qt::CaseInsensitive)) name += ".piscene";
    const QString path = QDir::cleanPath(QDir(currentDir_).filePath(name));
    Scene sc;
    sc.Clear();
    std::string err;
    if (SceneSerializer::SaveToFile(sc, path.toStdString(), err)) {
        Refresh();
        emit fileCreated(path);
    }
}

void FilePanelWidget::OnImportAsset() {
    if (currentDir_.isEmpty()) return;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, "Import Assets", {},
        "Assets & Archives (*.zip *.uasset *.obj *.fbx *.glb *.gltf *.abc *.usd *.usda *.usdc *.usdz *.drc *.png *.jpg *.jpeg *.bmp *.tga *.webp *.wav *.mp3 *.ogg *.flac *.lua *.muss *.piblueprint);;All Files (*)");
    for (const QString& src : files) {
        const QString dst = QDir(currentDir_).filePath(QFileInfo(src).fileName());
        if (!QFile::exists(dst)) QFile::copy(src, dst);
    }
    Refresh();
}

void FilePanelWidget::OnRenameSelected() {
    const QString path = SelectedFilePath();
    if (path.isEmpty()) return;
    const QFileInfo fi(path);
    bool ok = false;
    const QString newName = QInputDialog::getText(this, "Rename", "New name:", QLineEdit::Normal, fi.fileName(), &ok).trimmed();
    if (!ok || newName.isEmpty() || newName == fi.fileName()) return;
    const QString target = QDir(fi.absolutePath()).filePath(newName);
    QFile::rename(path, target);
    Refresh();
}

void FilePanelWidget::OnDuplicateSelected() {
    const QString path = SelectedFilePath();
    if (path.isEmpty() || QFileInfo(path).isDir()) return;
    const QFileInfo fi(path);
    const QString ext = fi.completeSuffix();
    QString candidate = QDir(fi.absolutePath()).filePath(fi.baseName() + "_copy" + (ext.isEmpty() ? "" : ("." + ext)));
    int n = 2;
    while (QFile::exists(candidate)) {
        candidate = QDir(fi.absolutePath()).filePath(fi.baseName() + "_copy" + QString::number(n++) + (ext.isEmpty() ? "" : ("." + ext)));
    }
    QFile::copy(path, candidate);
    Refresh();
}

void FilePanelWidget::OnDeleteSelected() {
    const QString path = SelectedFilePath();
    if (path.isEmpty()) return;
    const QFileInfo fi(path);
    if (QMessageBox::question(this, "Delete", "Delete '" + fi.fileName() + "'?",
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    if (fi.isDir()) QDir(path).removeRecursively();
    else QFile::remove(path);
    Refresh();
}

void FilePanelWidget::OnRevealSelected() {
    const QString path = SelectedFilePath();
    const QString target = path.isEmpty() ? currentDir_ : (QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath());
    QDesktopServices::openUrl(QUrl::fromLocalFile(target));
}

void FilePanelWidget::OnCopySelectedPath() {
    const QString path = SelectedFilePath();
    if (!path.isEmpty()) QApplication::clipboard()->setText(path);
}

class DraggableFileListWidget : public QListWidget {
public:
    using QListWidget::QListWidget;
protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        auto* md = new QMimeData();
        QList<QUrl> urls;
        for (QListWidgetItem* item : items) {
            if (!item) continue;
            const QString p = item->data(Qt::UserRole).toString();
            if (!p.isEmpty()) urls.push_back(QUrl::fromLocalFile(p));
        }
        md->setUrls(urls);
        return md;
    }
};

} // namespace Pi
