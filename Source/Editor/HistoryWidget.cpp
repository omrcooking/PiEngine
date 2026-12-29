#include "Editor/HistoryWidget.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace Pi {

HistoryWidget::HistoryWidget(QWidget* parent)
    : QWidget(parent) {
    setStyleSheet(
        "QWidget { background:#11151E; color:#DCE2EE; font-family:'Inter','Segoe UI'; font-size:12px; }"
        "QPushButton { background:#1C2332; color:#DCE2EE; border:none; border-radius:5px; padding:4px 10px; font-weight:600; }"
        "QPushButton:hover { background:#273147; }"
        "QListWidget { background:#141923; border:1px solid #20283A; border-radius:6px; outline:none; }"
        "QListWidget::item { padding:4px 8px; border-radius:4px; }"
        "QListWidget::item:selected { background:#274473; color:#FFFFFF; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 5, 6, 6);
    root->setSpacing(5);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);
    auto* title = new QLabel("Undo / Redo History");
    title->setStyleSheet("font-weight:700; color:#E8EEF9;");
    undoBtn_ = new QPushButton("Undo");
    redoBtn_ = new QPushButton("Redo");
    clearBtn_ = new QPushButton("Clear");
    bar->addWidget(title);
    bar->addStretch(1);
    bar->addWidget(undoBtn_);
    bar->addWidget(redoBtn_);
    bar->addWidget(clearBtn_);
    root->addLayout(bar);

    list_ = new QListWidget();
    root->addWidget(list_, 1);

    connect(undoBtn_, &QPushButton::clicked, this, &HistoryWidget::undoRequested);
    connect(redoBtn_, &QPushButton::clicked, this, &HistoryWidget::redoRequested);
    connect(clearBtn_, &QPushButton::clicked, this, &HistoryWidget::clearRequested);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        const int kind = item->data(Qt::UserRole).toInt();
        const int idx = item->data(Qt::UserRole + 1).toInt();
        if (kind == 1) emit jumpToUndoIndex(idx);
        else if (kind == 2) emit jumpToRedoIndex(idx);
    });
}

void HistoryWidget::SetHistoryState(const QStringList& undoLabels, const QStringList& redoLabels) {
    list_->clear();
    undoBtn_->setEnabled(!undoLabels.isEmpty());
    redoBtn_->setEnabled(!redoLabels.isEmpty());
    clearBtn_->setEnabled(!undoLabels.isEmpty() || !redoLabels.isEmpty());

    for (int i = 0; i < undoLabels.size(); ++i) {
        auto* it = new QListWidgetItem(QString("%1.  %2").arg(i + 1).arg(undoLabels[i]), list_);
        it->setData(Qt::UserRole, 1);
        it->setData(Qt::UserRole + 1, i);
        it->setForeground(QColor("#A9B6CE"));
    }

    auto* cur = new QListWidgetItem(QString::fromUtf8("\xE2\x96\xB8  Current State"), list_);
    cur->setData(Qt::UserRole, 0);
    cur->setForeground(QColor("#5EB0FF"));
    QFont f = cur->font();
    f.setBold(true);
    cur->setFont(f);
    list_->setCurrentItem(cur);

    for (int i = redoLabels.size() - 1; i >= 0; --i) {
        auto* it = new QListWidgetItem(QString("   (redo) %1").arg(redoLabels[i]), list_);
        it->setData(Qt::UserRole, 2);
        it->setData(Qt::UserRole + 1, i);
        it->setForeground(QColor("#69758C"));
    }
}

} // namespace Pi
