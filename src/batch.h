// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QDialog>
#include <QFileInfo>
#include <QSize>
#include <QString>

namespace Batch {

// Replaces {name} (file name without extension), {ext}, {n} (position, 3 digits),
// {date} (modified, yyyyMMdd) and {parent} (folder name).
QString expandName(const QString &pattern, const QFileInfo &file, int position);

// Looks for an empty or colliding target name; returns a message or an empty string.
QString checkNames(const QStringList &paths, const QStringList &newNames);

// The order to rename in, as indexes: a file whose new name is the name of another file
// of the list goes after that file has moved away. Empty if the names go round in a circle.
QList<int> renameOrder(const QStringList &paths, const QStringList &newNames);

struct ConvertOptions
{
    QString format;           // "jpg", "png", "webp", ... or empty to keep each file's own
    int quality = 90;         // 1-100, for formats that use it
    int longSide = 0;         // 0 keeps the size; otherwise the longer side is at most this
    int rotate = 0;           // 0, 90, 180 or 270 degrees clockwise
    QString folder;           // where the copies go
    QString suffix = QStringLiteral("-edited");
};

// Writes a changed copy and never touches the original. The copy has no EXIF data
// (so also no location); the orientation stored in the file is applied to the pixels.
// Returns an error, or an empty string, and the path written.
QString convert(const QString &source, const ConvertOptions &options, QString *written = nullptr);

} // namespace Batch

class ConvertDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ConvertDialog(const QString &defaultFolder, QWidget *parent = nullptr);
    Batch::ConvertOptions options() const;

private:
    struct Widgets;
    Widgets *w;
    QString m_folder;
};
