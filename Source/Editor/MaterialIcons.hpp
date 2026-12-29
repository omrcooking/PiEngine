#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace Pi {

// Loads and tints official Google Material Design Icons SVGs from
// Resources/icons/material/<name>.svg (Apache 2.0, google/material-design-icons).
class MaterialIcons {
public:
    static QIcon Get(const char* name, const QColor& color = QColor(0xe4, 0xe7, 0xec), int logicalSize = 20);
    static QPixmap Pixmap(const char* name, const QColor& color = QColor(0xe4, 0xe7, 0xec), int logicalSize = 20);
    static void ClearCache();
};

} // namespace Pi
