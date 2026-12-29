#include "Editor/CommandPaletteDialog.hpp"

#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

namespace Pi {

CommandPaletteDialog::CommandPaletteDialog(std::vector<PaletteCommand> commands, QWidget* parent)
    : QDialog(parent), commands_(std::move(commands)) {
    setWindowTitle("Command Palette");
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
    resize(560, 410);
    setStyleSheet(
        "QDialog { background:#121620; border:1px solid #2A354E; border-radius:8px; }"
        "QLineEdit { background:#181E2C; color:#EEF3FC; border:1px solid #2F3B57; border-radius:6px; padding:8px 10px; font-size:13px; font-family:'Inter','Segoe UI'; }"
        "QListWidget { background:#121620; color:#D8E0F0; border:none; outline:none; font-size:12px; font-family:'Inter','Segoe UI'; }"
        "QListWidget::item { padding:7px 10px; border-radius:5px; }"
        "QListWidget::item:selected { background:#3975D6; color:#FFFFFF; }"
        "QListWidget::item:hover:!selected { background:#1D2537; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    searchEdit_ = new QLineEdit();
    searchEdit_->setPlaceholderText("Type a command, entity name, or project file...");
    searchEdit_->installEventFilter(this);

    listWidget_ = new QListWidget();
    listWidget_->setUniformItemSizes(true);

    root->addWidget(searchEdit_);
    root->addWidget(listWidget_, 1);

    connect(searchEdit_, &QLineEdit::textChanged, this, &CommandPaletteDialog::OnFilterChanged);
    connect(listWidget_, &QListWidget::itemActivated, this, [this](QListWidgetItem*) { ExecuteSelected(); });

    OnFilterChanged({});
    searchEdit_->setFocus();
}

bool CommandPaletteDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == searchEdit_ && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Down && listWidget_->count() > 0) {
            listWidget_->setCurrentRow(std::min(listWidget_->count() - 1, listWidget_->currentRow() + 1));
            return true;
        }
        if (ke->key() == Qt::Key_Up && listWidget_->count() > 0) {
            listWidget_->setCurrentRow(std::max(0, listWidget_->currentRow() - 1));
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            ExecuteSelected();
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            reject();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void CommandPaletteDialog::OnFilterChanged(const QString& text) {
    listWidget_->clear();
    const QString needle = text.trimmed().toLower();
    for (int i = 0; i < static_cast<int>(commands_.size()); ++i) {
        const auto& c = commands_[i];
        const QString hay = (c.category + " " + c.title + " " + c.detail).toLower();
        if (!needle.isEmpty()) {
            bool allMatch = true;
            for (const QString& tok : needle.split(' ', Qt::SkipEmptyParts)) {
                if (!hay.contains(tok)) { allMatch = false; break; }
            }
            if (!allMatch) continue;
        }
        QString display = QString("[%1]  %2").arg(c.category, c.title);
        if (!c.detail.isEmpty()) display += QString("   ·  %1").arg(c.detail);
        auto* it = new QListWidgetItem(display, listWidget_);
        it->setData(Qt::UserRole, i);
    }
    if (listWidget_->count() > 0) {
        listWidget_->setCurrentRow(0);
    }
}

void CommandPaletteDialog::ExecuteSelected() {
    auto* it = listWidget_->currentItem();
    if (!it) { reject(); return; }
    const int idx = it->data(Qt::UserRole).toInt();
    if (idx >= 0 && idx < static_cast<int>(commands_.size()) && commands_[idx].callback) {
        auto cb = commands_[idx].callback;
        accept();
        cb();
    } else {
        reject();
    }
}

} // namespace Pi
