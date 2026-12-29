#pragma once

#include <QStringList>
#include <QWidget>

class QListWidget;
class QPushButton;

namespace Pi {

class HistoryWidget : public QWidget {
    Q_OBJECT

public:
    explicit HistoryWidget(QWidget* parent = nullptr);

    void SetHistoryState(const QStringList& undoLabels, const QStringList& redoLabels);

signals:
    void undoRequested();
    void redoRequested();
    void clearRequested();
    void jumpToUndoIndex(int undoIndex);
    void jumpToRedoIndex(int redoIndex);

private:
    QListWidget* list_ = nullptr;
    QPushButton* undoBtn_ = nullptr;
    QPushButton* redoBtn_ = nullptr;
    QPushButton* clearBtn_ = nullptr;
};

} // namespace Pi
