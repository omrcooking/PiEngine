#pragma once

#include "Core/ScriptEngine.hpp"

#include <QDialog>
#include <cstdint>
#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace Pi {

class ScriptEditorDialog : public QDialog {
    Q_OBJECT

public:
    ScriptEditorDialog(
        ScriptEngine* scriptEngine,
        uint32_t entityId,
        const std::string& entityName,
        const std::string& filePath,
        QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;

private slots:
    void OnSave();
    void OnRun();
    void OnCheck();
    void OnEmitIr();
    void OnApplyTemplate(int index);

private:
    void LoadFromFile();
    void SetStatus(const QString& text, bool isError = false);

    ScriptEngine* scriptEngine_ = nullptr;
    uint32_t entityId_ = 0;
    std::string entityName_;
    std::string filePath_;
    ScriptLanguage lang_ = ScriptLanguage::Unknown;

    QLabel* headerLabel_ = nullptr;
    QComboBox* templateCombo_ = nullptr;
    std::vector<QString> templatePaths_;
    QPlainTextEdit* codeEdit_ = nullptr;
    QPlainTextEdit* outputEdit_ = nullptr;
    QPushButton* saveBtn_ = nullptr;
    QPushButton* runBtn_ = nullptr;
    QPushButton* checkBtn_ = nullptr;
    QPushButton* emitIrBtn_ = nullptr;
    bool darkBarApplied_ = false;
};

} // namespace Pi
