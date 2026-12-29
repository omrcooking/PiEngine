#pragma once

#include <QWidget>

class QLabel;
class QMenuBar;
class QPushButton;

namespace Pi {

class WindowControlButton;

class CustomTitleBar : public QWidget {
    Q_OBJECT

public:
    explicit CustomTitleBar(QWidget* parent = nullptr);

    QMenuBar* MenuBar() const { return menuBar_; }
    void SetTitleText(const QString& text);
    void SetMaximized(bool maximized);

    // Returns true if global screen point falls on draggable empty space (not menus or window buttons).
    bool IsDraggableAt(const QPoint& localPos) const;

signals:
    void minimizeRequested();
    void maximizeRestoreRequested();
    void closeRequested();

private:
    QMenuBar* menuBar_ = nullptr;
    QWidget* rightStrip_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    WindowControlButton* minimizeBtn_ = nullptr;
    WindowControlButton* maximizeBtn_ = nullptr;
    WindowControlButton* closeBtn_ = nullptr;
};

} // namespace Pi
