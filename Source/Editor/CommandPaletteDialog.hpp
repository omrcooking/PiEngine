#pragma once

#include <QDialog>
#include <QString>

#include <functional>
#include <vector>

class QLineEdit;
class QListWidget;

namespace Pi {

struct PaletteCommand {
    QString category;
    QString title;
    QString detail;
    std::function<void()> callback;
};

class CommandPaletteDialog : public QDialog {
    Q_OBJECT

public:
    explicit CommandPaletteDialog(std::vector<PaletteCommand> commands, QWidget* parent = nullptr);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void OnFilterChanged(const QString& text);
    void ExecuteSelected();

private:
    std::vector<PaletteCommand> commands_;
    QLineEdit* searchEdit_ = nullptr;
    QListWidget* listWidget_ = nullptr;
};

} // namespace Pi
