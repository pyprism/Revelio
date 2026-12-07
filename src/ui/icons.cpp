// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/icons.h"

#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

namespace Icons {

namespace {

QPixmap paint(const QString &name, const QColor &color, int size)
{
    QSvgRenderer renderer(QStringLiteral(":/icons/ui/%1.svg").arg(name));
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    if (!renderer.isValid())
        return pixmap;
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    // The drawing is black: keep its shape, take the color.
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}

} // namespace

QIcon get(const QString &name, const QColor &color)
{
    if (name.isEmpty())
        return {}; // a button whose icon is set later has none yet
    static QHash<QString, QIcon> cache;
    const QString key = name + QLatin1Char('/') + color.name(QColor::HexArgb);
    auto found = cache.constFind(key);
    if (found != cache.constEnd())
        return *found;
    QIcon icon;
    for (int size : {16, 20, 24, 32, 40, 48}) // sharp at 1x and 2x
        icon.addPixmap(paint(name, color, size));
    cache.insert(key, icon);
    return icon;
}

} // namespace Icons
