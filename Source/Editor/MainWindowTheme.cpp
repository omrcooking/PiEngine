#include "Editor/MainWindow.hpp"

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QString>

namespace Pi {

void MainWindow::ApplyDarkTheme() {
    QPalette pal;
    pal.setColor(QPalette::Window, QColor(0x0c, 0x0d, 0x0c));
    pal.setColor(QPalette::WindowText, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::Base, QColor(0x0c, 0x0d, 0x0c));
    pal.setColor(QPalette::AlternateBase, QColor(0x12, 0x13, 0x12));
    pal.setColor(QPalette::ToolTipBase, QColor(0x1a, 0x1a, 0x1a));
    pal.setColor(QPalette::ToolTipText, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::Text, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::Button, QColor(0x1a, 0x1a, 0x1a));
    pal.setColor(QPalette::ButtonText, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::BrightText, QColor(0xff, 0xff, 0xff));
    pal.setColor(QPalette::Highlight, QColor(0x39, 0x75, 0xd6));
    pal.setColor(QPalette::HighlightedText, QColor(0xff, 0xff, 0xff));
    pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6c, 0x73, 0x80));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6c, 0x73, 0x80));
    qApp->setPalette(pal);

    setStyleSheet(R"(
        QMainWindow {
            background-color: #0c0d0c;
        }
        QMenuBar {
            background-color: #0c0d0c;
            border-bottom: 1px solid #222422;
            padding: 2px 4px;
        }
        QMenuBar::item {
            padding: 4px 10px;
            background: transparent;
            border-radius: 3px;
        }
        QMenuBar::item:selected {
            background-color: #1a1a1a;
        }
        QMenu {
            background-color: #121312;
            border: 1px solid #222422;
            padding: 4px;
        }
        QMenu::item {
            padding: 5px 22px 5px 12px;
            border-radius: 3px;
        }
        QMenu::item:selected {
            background-color: #3975d6;
            color: #ffffff;
        }
        QMenu::separator {
            height: 1px;
            background-color: #222422;
            margin: 4px 8px;
        }
        QToolBar {
            background-color: #0c0d0c;
            border-bottom: 1px solid #222422;
            spacing: 4px;
            padding: 4px 6px;
        }
        QToolButton {
            background-color: #1a1a1a;
            border: none;
            border-radius: 5px;
            padding: 5px 10px;
            color: #e4e7ec;
        }
        QToolButton:hover {
            background-color: #262626;
        }
        QToolButton:pressed {
            background-color: #3975d6;
            color: #ffffff;
        }
        QToolButton:checked {
            background-color: #3975d6;
            color: #ffffff;
        }
        QToolButton:disabled {
            color: #5f6673;
            background-color: #141414;
        }
        QDockWidget {
            titlebar-close-icon: none;
            font-weight: 600;
            color: #dce0e8;
        }
        QDockWidget::title {
            background-color: #0c0d0c;
            border: 1px solid #222422;
            padding: 6px 8px;
            text-align: left;
        }
        QTreeWidget, QPlainTextEdit {
            background-color: #0c0d0c;
            border: 1px solid #222422;
            selection-background-color: #3975d6;
            alternate-background-color: #121312;
        }
        QTreeWidget::item {
            padding: 3px 4px;
        }
        QLineEdit, QDoubleSpinBox, QComboBox {
            background-color: #121312;
            border: 1px solid #222422;
            border-radius: 4px;
            padding: 3px 6px;
            color: #e4e7ec;
        }
        QLineEdit:focus, QDoubleSpinBox:focus, QComboBox:focus {
            border-color: #3975d6;
        }
        QPushButton {
            background-color: #1a1a1a;
            border: none;
            border-radius: 5px;
            padding: 5px 11px;
            color: #e4e7ec;
        }
        QPushButton:hover {
            background-color: #262626;
        }
        QPushButton:pressed {
            background-color: #3975d6;
            color: #ffffff;
        }
        QPushButton:disabled {
            color: #5f6673;
            background-color: #141414;
        }
        QGroupBox {
            border: 1px solid #222422;
            border-radius: 5px;
            margin-top: 10px;
            padding-top: 10px;
            font-weight: 600;
            color: #c8cdd8;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 4px;
        }
        QTabWidget::pane {
            border: 1px solid #222422;
            background-color: #0c0d0c;
        }
        QTabBar::tab {
            background-color: #121312;
            border: none;
            border-bottom: 2px solid transparent;
            padding: 6px 12px;
            margin-right: 2px;
        }
        QTabBar::tab:selected {
            background-color: #0c0d0c;
            color: #ffffff;
            border-bottom: 2px solid #3975d6;
        }
        QStatusBar {
            background-color: #0c0d0c;
            border-top: 1px solid #222422;
            color: #b7becb;
        }
        QStatusBar QLabel {
            padding: 0 8px;
        }
        QSplitter::handle {
            background-color: #222422;
        }
        QScrollArea {
            border: none;
            background-color: #0c0d0c;
        }
    )");
}


} // namespace Pi
