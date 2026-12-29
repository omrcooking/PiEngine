#include "Editor/ScriptEditorDialog.hpp"
#include "Editor/ProjectManager.hpp"

#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextStream>
#include <QVBoxLayout>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

#include <vector>

namespace Pi {

namespace {

// -----------------------------------------------------------------------------
// Syntax Highlighter for Muss 0.5.0 and Lua 5.4.7
// -----------------------------------------------------------------------------
class ScriptSyntaxHighlighter : public QSyntaxHighlighter {
public:
    ScriptSyntaxHighlighter(QTextDocument* doc, ScriptLanguage lang)
        : QSyntaxHighlighter(doc), lang_(lang) {
        auto makeFmt = [](const char* hex, bool bold = false, bool italic = false) {
            QTextCharFormat f;
            f.setForeground(QColor(hex));
            if (bold) f.setFontWeight(QFont::Bold);
            if (italic) f.setFontItalic(true);
            return f;
        };

        const QTextCharFormat kwFmt      = makeFmt("#c678dd", true);
        const QTextCharFormat typeFmt    = makeFmt("#e5c07b");
        const QTextCharFormat constFmt   = makeFmt("#d19a66");
        const QTextCharFormat funcFmt    = makeFmt("#61afef");
        const QTextCharFormat piApiFmt   = makeFmt("#56b6c2", true);
        const QTextCharFormat numFmt     = makeFmt("#d19a66");
        const QTextCharFormat opFmt      = makeFmt("#abb2bf");
        const QTextCharFormat strFmt     = makeFmt("#98c379");
        const QTextCharFormat interpFmt  = makeFmt("#e06c75");
        commentFmt_                      = makeFmt("#6b7385", false, true);

        if (lang_ == ScriptLanguage::Muss) {
            const QStringList kws{
                "fn", "use", "if", "elif", "else", "for", "in", "while", "return",
                "and", "or", "not", "break", "continue", "struct", "enum", "match",
                "case", "class", "import", "from", "as", "let", "mut", "const",
                "pub", "async", "await", "try", "catch", "throw", "pass", "with",
                "yield", "defer", "type", "trait", "impl"
            };
            rules_.push_back({QRegularExpression("\\b(?:" + kws.join('|') + ")\\b"), kwFmt});

            const QStringList types{
                "int", "float", "str", "bool", "list", "dict", "map", "set", "void",
                "any", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64",
                "f32", "f64", "vec2", "vec3", "vec4"
            };
            rules_.push_back({QRegularExpression("\\b(?:" + types.join('|') + ")\\b"), typeFmt});
            rules_.push_back({QRegularExpression(R"(\b(?:true|false|True|False|none|None|nil|null|self)\b)"), constFmt});
            rules_.push_back({QRegularExpression(R"(->|=>|==|!=|<=|>=)"), opFmt});
            rules_.push_back({QRegularExpression(R"(\b[A-Za-z_][A-Za-z0-9_]*(?=\s*\())"), funcFmt});
            rules_.push_back({QRegularExpression(R"(\bpi_[A-Za-z0-9_]+\b)"), piApiFmt});
            rules_.push_back({QRegularExpression(R"(\b0[xX][0-9A-Fa-f]+\b|\b\d+(?:\.\d+)?(?:[eE][+-]?\d+)?\b)"), numFmt});
            rules_.push_back({QRegularExpression(R"(f?"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*')"), strFmt});
            interpRule_ = QRegularExpression(R"(\{[^}\n]*\})");
            interpFmt_ = interpFmt;
            singleCommentRe_ = QRegularExpression(R"(#[^\n]*)");
        } else {
            // Lua 5.4.7
            const QStringList kws{
                "local", "function", "end", "if", "then", "elseif", "else", "for",
                "in", "while", "do", "repeat", "until", "return", "break", "goto",
                "and", "or", "not"
            };
            rules_.push_back({QRegularExpression("\\b(?:" + kws.join('|') + ")\\b"), kwFmt});
            rules_.push_back({QRegularExpression(R"(\b(?:true|false|nil)\b)"), constFmt});
            const QStringList libs{
                "math", "string", "table", "os", "io", "coroutine", "ipairs", "pairs",
                "tonumber", "tostring", "pcall", "xpcall", "dofile", "require", "type",
                "print", "log"
            };
            rules_.push_back({QRegularExpression("\\b(?:" + libs.join('|') + ")\\b"), typeFmt});
            rules_.push_back({QRegularExpression(R"(\b[A-Za-z_][A-Za-z0-9_]*(?=\s*\())"), funcFmt});
            rules_.push_back({QRegularExpression(R"(\b(?:entity|camera|input|hud|particle|weather|audio|vehicle|render|grass|mesh|gamepad)_[A-Za-z0-9_]+\b|\b(?:http_post|file_read_text)\b)"), piApiFmt});
            rules_.push_back({QRegularExpression(R"(\b0[xX][0-9A-Fa-f]+\b|\b\d+(?:\.\d+)?(?:[eE][+-]?\d+)?\b)"), numFmt});
            rules_.push_back({QRegularExpression(R"("(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*')"), strFmt});
            singleCommentRe_ = QRegularExpression(R"(--[^\n]*)");
            luaBlockStart_ = QRegularExpression(R"(--\[\[)");
            luaBlockEnd_ = QRegularExpression(R"(\]\])");
        }
    }

protected:
    void highlightBlock(const QString& text) override {
        for (const Rule& r : rules_) {
            auto it = r.re.globalMatch(text);
            while (it.hasNext()) {
                const auto m = it.next();
                setFormat(m.capturedStart(), m.capturedLength(), r.fmt);
            }
        }

        // Highlight {expr} interpolations inside Muss f-strings
        if (lang_ == ScriptLanguage::Muss && interpRule_.isValid()) {
            const QRegularExpression fstrRe(R"(f"(?:[^"\\]|\\.)*")");
            auto fit = fstrRe.globalMatch(text);
            while (fit.hasNext()) {
                const auto fm = fit.next();
                auto iit = interpRule_.globalMatch(fm.captured(0));
                while (iit.hasNext()) {
                    const auto im = iit.next();
                    setFormat(fm.capturedStart() + im.capturedStart(), im.capturedLength(), interpFmt_);
                }
            }
        }

        // Single-line comments override everything inside them
        if (singleCommentRe_.isValid()) {
            auto cit = singleCommentRe_.globalMatch(text);
            while (cit.hasNext()) {
                const auto m = cit.next();
                setFormat(m.capturedStart(), m.capturedLength(), commentFmt_);
            }
        }

        // Lua multi-line --[[ ... ]] comments
        if (lang_ == ScriptLanguage::Lua) {
            setCurrentBlockState(0);
            int startIdx = (previousBlockState() == 1) ? 0 : text.indexOf(luaBlockStart_);
            while (startIdx >= 0) {
                const auto endMatch = luaBlockEnd_.match(text, startIdx);
                const int endIdx = endMatch.hasMatch() ? endMatch.capturedStart() : -1;
                int len = 0;
                if (endIdx == -1) {
                    setCurrentBlockState(1);
                    len = text.length() - startIdx;
                } else {
                    len = endIdx - startIdx + endMatch.capturedLength();
                }
                setFormat(startIdx, len, commentFmt_);
                startIdx = (endIdx == -1) ? -1 : text.indexOf(luaBlockStart_, startIdx + len);
            }
        }
    }

private:
    struct Rule {
        QRegularExpression re;
        QTextCharFormat fmt;
    };

    ScriptLanguage lang_;
    std::vector<Rule> rules_;
    QTextCharFormat commentFmt_;
    QTextCharFormat interpFmt_;
    QRegularExpression interpRule_;
    QRegularExpression singleCommentRe_;
    QRegularExpression luaBlockStart_;
    QRegularExpression luaBlockEnd_;
};

// -----------------------------------------------------------------------------
// Code Editor with Line Number Gutter & Current-Line Highlight
// -----------------------------------------------------------------------------
class CodeEditorWidget : public QPlainTextEdit {
public:
    explicit CodeEditorWidget(QWidget* parent = nullptr)
        : QPlainTextEdit(parent), lineNumberArea_(new LineNumberArea(this)) {
        setLineWrapMode(QPlainTextEdit::NoWrap);
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this](int) {
            setViewportMargins(LineNumberAreaWidth(), 0, 0, 0);
        });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
            if (dy) lineNumberArea_->scroll(0, dy);
            else lineNumberArea_->update(0, rect.y(), lineNumberArea_->width(), rect.height());
            if (rect.contains(viewport()->rect())) setViewportMargins(LineNumberAreaWidth(), 0, 0, 0);
        });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this]() {
            HighlightCurrentLine();
        });
        setViewportMargins(LineNumberAreaWidth(), 0, 0, 0);
        HighlightCurrentLine();
    }

    int LineNumberAreaWidth() const {
        int digits = 2;
        int maxVal = qMax(1, blockCount());
        while (maxVal >= 10) { maxVal /= 10; ++digits; }
        return 18 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QPlainTextEdit::resizeEvent(e);
        const QRect cr = contentsRect();
        lineNumberArea_->setGeometry(QRect(cr.left(), cr.top(), LineNumberAreaWidth(), cr.height()));
    }

private:
    class LineNumberArea : public QWidget {
    public:
        explicit LineNumberArea(CodeEditorWidget* editor) : QWidget(editor), editor_(editor) {}
        QSize sizeHint() const override { return QSize(editor_->LineNumberAreaWidth(), 0); }
    protected:
        void paintEvent(QPaintEvent* event) override { editor_->PaintLineNumbers(event); }
    private:
        CodeEditorWidget* editor_;
    };

    void HighlightCurrentLine() {
        QList<QTextEdit::ExtraSelection> extras;
        if (!isReadOnly()) {
            QTextEdit::ExtraSelection sel;
            sel.format.setBackground(QColor("#1a202c"));
            sel.format.setProperty(QTextFormat::FullWidthSelection, true);
            sel.cursor = textCursor();
            sel.cursor.clearSelection();
            extras.append(sel);
        }
        setExtraSelections(extras);
    }

    void PaintLineNumbers(QPaintEvent* event) {
        QPainter painter(lineNumberArea_);
        painter.fillRect(event->rect(), QColor("#12161e"));
        painter.setPen(QColor("#232936"));
        painter.drawLine(lineNumberArea_->width() - 1, event->rect().top(),
                         lineNumberArea_->width() - 1, event->rect().bottom());

        QTextBlock block = firstVisibleBlock();
        int blockNumber = block.blockNumber();
        int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
        int bottom = top + qRound(blockBoundingRect(block).height());
        const int curBlock = textCursor().blockNumber();

        while (block.isValid() && top <= event->rect().bottom()) {
            if (block.isVisible() && bottom >= event->rect().top()) {
                painter.setPen(blockNumber == curBlock ? QColor("#aeb9cc") : QColor("#566075"));
                painter.setFont(font());
                painter.drawText(0, top, lineNumberArea_->width() - 10, fontMetrics().height(),
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(blockNumber + 1));
            }
            block = block.next();
            top = bottom;
            bottom = top + qRound(blockBoundingRect(block).height());
            ++blockNumber;
        }
    }

    LineNumberArea* lineNumberArea_ = nullptr;
};

} // namespace

ScriptEditorDialog::ScriptEditorDialog(
    ScriptEngine* scriptEngine,
    uint32_t entityId,
    const std::string& entityName,
    const std::string& filePath,
    QWidget* parent)
    : QDialog(parent),
      scriptEngine_(scriptEngine),
      entityId_(entityId),
      entityName_(entityName),
      filePath_(filePath),
      lang_(ScriptEngine::DetectLanguage(filePath)) {
    // True independent top-level window with native Minimize, Maximize/Restore, Close & backgrounding
    setWindowFlags(Qt::Window | Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint | Qt::WindowCloseButtonHint);
    setAttribute(Qt::WA_DeleteOnClose, true);
    setModal(false);
    setMinimumSize(720, 480);

    const QString langName = (lang_ == ScriptLanguage::Muss) ? "Muss 0.5.0" :
                             (lang_ == ScriptLanguage::Lua ? "Lua 5.4.7" : "Script");
    setWindowTitle(QString("Pi Script Editor — %1 (%2)").arg(QString::fromStdString(entityName), langName));

    setStyleSheet(
        "QDialog { background: #101319; color: #e6eaf2; }"
        "QLabel { color: #d6dce8; }"
        "QPlainTextEdit { background: #0e1117; color: #e6eaf2; border: 1px solid #202634; border-radius: 6px; padding: 6px; selection-background-color: #2b4e86; }"
        "QComboBox { background: #1b202b; color: #e6eaf2; border: none; border-radius: 6px; padding: 5px 10px; font-weight: 500; }"
        "QComboBox:hover { background: #252c3b; }"
        "QComboBox QAbstractItemView { background: #161a23; color: #e6eaf2; border: 1px solid #262e3e; selection-background-color: #3975d6; }"
        "QPushButton { background: #1f2532; color: #e6eaf2; border: none; border-radius: 6px; padding: 6px 15px; font-weight: 600; }"
        "QPushButton:hover { background: #2b3344; }"
        "QPushButton:disabled { color: #566075; background: #161a22; }"
        "QPushButton#primaryBtn { background: #3975d6; color: #ffffff; }"
        "QPushButton#primaryBtn:hover { background: #4683e3; }"
        "QSplitter::handle { background: #1c222e; height: 4px; }"
        "QSplitter::handle:hover { background: #3975d6; }"
        "QScrollBar:vertical, QScrollBar:horizontal { background: #0e1117; width: 10px; height: 10px; }"
        "QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background: #283040; border-radius: 4px; min-height: 24px; min-width: 24px; }"
        "QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 10, 14, 12);
    root->setSpacing(8);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(10);
    headerLabel_ = new QLabel(QString("<b>%1</b>  ·  <span style='color:#8d97ab;'>%2</span>  ·  <span style='color:#6aa2ff; font-weight:600;'>%3</span>")
        .arg(QString::fromStdString(entityName), QString::fromStdString(filePath), langName));
    headerLabel_->setWordWrap(false);
    headerRow->addWidget(headerLabel_, 1);

    templateCombo_ = new QComboBox();
    templateCombo_->addItem("Insert Template...");
    templatePaths_.clear();
    const QString ext = (lang_ == ScriptLanguage::Muss) ? QStringLiteral("muss") : QStringLiteral("lua");
    for (const ScriptTemplateInfo& info : ProjectManager::DiscoverScriptTemplates(ext)) {
        templateCombo_->addItem(info.name);
        templatePaths_.push_back(info.filePath);
    }
    headerRow->addWidget(templateCombo_);

    saveBtn_ = new QPushButton("Save (Ctrl+S)");
    saveBtn_->setObjectName("primaryBtn");
    runBtn_ = new QPushButton("Run");
    checkBtn_ = new QPushButton("Check (Muss)");
    emitIrBtn_ = new QPushButton("Emit IR");
    checkBtn_->setVisible(lang_ == ScriptLanguage::Muss);
    emitIrBtn_->setVisible(lang_ == ScriptLanguage::Muss);

    headerRow->addWidget(saveBtn_);
    headerRow->addWidget(runBtn_);
    headerRow->addWidget(checkBtn_);
    headerRow->addWidget(emitIrBtn_);
    root->addLayout(headerRow);

    auto* splitter = new QSplitter(Qt::Vertical);
    codeEdit_ = new CodeEditorWidget();
    QFont mono("Cascadia Code");
    if (!QFontInfo(mono).family().contains("Cascadia", Qt::CaseInsensitive)) {
        mono = QFont("Consolas");
    }
    mono.setPointSize(11);
    mono.setStyleHint(QFont::Monospace);
    codeEdit_->setFont(mono);
    codeEdit_->setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(' ') * 4.0);
    new ScriptSyntaxHighlighter(codeEdit_->document(), lang_);
    splitter->addWidget(codeEdit_);

    outputEdit_ = new QPlainTextEdit();
    outputEdit_->setReadOnly(true);
    QFont outMono("Consolas", 9);
    outMono.setStyleHint(QFont::Monospace);
    outputEdit_->setFont(outMono);
    outputEdit_->setMinimumHeight(64);
    splitter->addWidget(outputEdit_);

    splitter->setStretchFactor(0, 5);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({760, 140});
    root->addWidget(splitter, 1);

    connect(saveBtn_, &QPushButton::clicked, this, &ScriptEditorDialog::OnSave);
    connect(runBtn_, &QPushButton::clicked, this, &ScriptEditorDialog::OnRun);
    connect(checkBtn_, &QPushButton::clicked, this, &ScriptEditorDialog::OnCheck);
    connect(emitIrBtn_, &QPushButton::clicked, this, &ScriptEditorDialog::OnEmitIr);
    connect(templateCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ScriptEditorDialog::OnApplyTemplate);

    auto* saveSc = new QShortcut(QKeySequence::Save, this);
    connect(saveSc, &QShortcut::activated, this, &ScriptEditorDialog::OnSave);

    LoadFromFile();
}

void ScriptEditorDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
#ifdef _WIN32
    if (!darkBarApplied_) {
        darkBarApplied_ = true;
        BOOL dark = TRUE;
        DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    }
#endif
}

void ScriptEditorDialog::LoadFromFile() {
    QFile f(QString::fromStdString(filePath_));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&f);
        in.setEncoding(QStringConverter::Utf8);
        codeEdit_->setPlainText(in.readAll());
        SetStatus("Loaded " + QString::fromStdString(filePath_));
    } else {
        SetStatus("New file — save to create " + QString::fromStdString(filePath_));
    }
}

void ScriptEditorDialog::SetStatus(const QString& text, bool isError) {
    outputEdit_->setStyleSheet(isError
        ? "QPlainTextEdit { background: #1c1315; color: #f59a9a; border: 1px solid #4d262c; border-radius: 6px; padding: 6px; }"
        : "QPlainTextEdit { background: #0e1117; color: #b7c4d8; border: 1px solid #202634; border-radius: 6px; padding: 6px; }");
    outputEdit_->setPlainText(text);
}

void ScriptEditorDialog::OnApplyTemplate(int index) {
    if (index <= 0) return;
    const size_t ti = static_cast<size_t>(index - 1);
    if (ti < templatePaths_.size()) {
        const QString tpl = ProjectManager::LoadScriptTemplateFile(templatePaths_[ti], QString::fromStdString(entityName_));
        if (!tpl.isEmpty()) {
            codeEdit_->setPlainText(tpl);
            SetStatus("Template inserted. Press Save (Ctrl+S) or Run.");
        }
    }
    templateCombo_->setCurrentIndex(0);
}

void ScriptEditorDialog::OnSave() {
    QFile f(QString::fromStdString(filePath_));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        SetStatus("Failed to save file: " + QString::fromStdString(filePath_), true);
        return;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << codeEdit_->toPlainText();
    f.close();
    SetStatus("Saved successfully: " + QString::fromStdString(filePath_));
}

void ScriptEditorDialog::OnRun() {
    OnSave();
    if (!scriptEngine_) return;
    std::string err;
    if (scriptEngine_->RunScriptFile(filePath_, err, entityId_, entityName_)) {
        SetStatus("Executed cleanly on '" + QString::fromStdString(entityName_) + "'. See Console for output.");
    } else {
        SetStatus("Run failed: " + QString::fromStdString(err), true);
    }
}

void ScriptEditorDialog::OnCheck() {
    OnSave();
    if (!scriptEngine_ || lang_ != ScriptLanguage::Muss) return;
    std::string report, err;
    if (scriptEngine_->CheckMussFile(filePath_, report, err)) {
        SetStatus(QString::fromStdString(report));
    } else {
        SetStatus(QString::fromStdString(err + "\n" + report), true);
    }
}

void ScriptEditorDialog::OnEmitIr() {
    OnSave();
    if (!scriptEngine_ || lang_ != ScriptLanguage::Muss) return;
    std::string ir, err;
    if (scriptEngine_->EmitMussIrFile(filePath_, 1, ir, err)) {
        SetStatus(QString("LLVM IR emitted (%1 bytes):\n%2").arg(ir.size()).arg(QString::fromStdString(ir.substr(0, 600))));
    } else {
        SetStatus(QString::fromStdString(err), true);
    }
}

} // namespace Pi
