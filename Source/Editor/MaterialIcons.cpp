#include "Editor/MaterialIcons.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

namespace Pi {
namespace {

QHash<QString, QByteArray> gSvgSourceCache;
QHash<QString, QIcon> gIconCache;

QString FindIconPath(const char* name) {
    const QString fileName = QString::fromLatin1(name) + ".svg";
    const QStringList roots{
        QCoreApplication::applicationDirPath() + "/Resources/icons/material",
        QDir::currentPath() + "/Source/Editor/Resources/icons/material",
        QDir::currentPath() + "/Resources/icons/material"
    };
    for (const QString& root : roots) {
        const QString full = root + "/" + fileName;
        if (QFile::exists(full)) {
            return full;
        }
    }
    return {};
}

QByteArray LoadSvgBytes(const char* name) {
    const QString key = QString::fromLatin1(name);
    if (auto it = gSvgSourceCache.constFind(key); it != gSvgSourceCache.constEnd()) {
        return it.value();
    }
    const QString path = FindIconPath(name);
    if (path.isEmpty()) {
        return {};
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = f.readAll();
    gSvgSourceCache.insert(key, bytes);
    return bytes;
}

} // namespace

QPixmap MaterialIcons::Pixmap(const char* name, const QColor& color, int logicalSize) {
    const int size = qMax(8, logicalSize);
    const int pxSize = size * 2; // crisp 2x HiDPI backing store
    QPixmap pm(pxSize, pxSize);
    pm.fill(Qt::transparent);

    const QByteArray raw = LoadSvgBytes(name);
    if (raw.isEmpty()) {
        pm.setDevicePixelRatio(2.0);
        return pm;
    }

    QSvgRenderer renderer(raw);
    if (!renderer.isValid()) {
        pm.setDevicePixelRatio(2.0);
        return pm;
    }

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&p, QRectF(0.0, 0.0, static_cast<qreal>(pxSize), static_cast<qreal>(pxSize)));
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(pm.rect(), color);
    p.end();

    pm.setDevicePixelRatio(2.0);
    return pm;
}

QIcon MaterialIcons::Get(const char* name, const QColor& color, int logicalSize) {
    const QString key = QString("%1|%2|%3")
        .arg(QString::fromLatin1(name))
        .arg(color.rgba(), 8, 16, QLatin1Char('0'))
        .arg(logicalSize);
    if (auto it = gIconCache.constFind(key); it != gIconCache.constEnd()) {
        return it.value();
    }
    const QIcon icon(Pixmap(name, color, logicalSize));
    gIconCache.insert(key, icon);
    return icon;
}

void MaterialIcons::ClearCache() {
    gSvgSourceCache.clear();
    gIconCache.clear();
}

} // namespace Pi
