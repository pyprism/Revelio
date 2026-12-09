// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QList>
#include <QPair>
#include <QStringList>

#include <functional>

class QPrinter;

// File operations. Each returns an empty string on success, otherwise a
// message for the user. Nothing here ever overwrites an existing file
// unless the caller says so. A file's XMP sidecars (Ratings::companions) go
// where it goes: renamed, copied, moved, trashed or deleted with it.
namespace FileOps {

QString rename(const QString &path, const QString &newName, QString *newPath = nullptr);
QString copyTo(const QString &path, const QString &directory, QString *newPath = nullptr);
QString moveTo(const QString &path, const QString &directory, QString *newPath = nullptr);
// "photo.jpg" becomes "photo (1).jpg" if the directory already has it.
QString freeName(const QString &directory, const QString &fileName);
// Writes atomically; the destination is untouched if encoding fails.
QString save(const QImage &image, const QString &destination);
// The same picture without the text a decoder found in the file (PNG text, XMP with a
// location, a description): a written copy must not carry it along.
QImage withoutText(const QImage &image);
QString permanentlyDelete(const QString &path);
// Changes a file's bytes: `change` gets them and returns the new ones, or sets `error`.
// The same length is written in place, which keeps what the file system knows of the
// file (creation date, links, tags); a new length replaces the file atomically. With
// `keepDate` the modification date stays as it was. A link changes the file it leads
// to. A read-only file is refused. Returns an error, or an empty string.
QString update(const QString &path,
               const std::function<QByteArray(const QByteArray &, QString *error)> &change,
               bool keepDate);
// Where each file went when it was moved to the trash: the file, then its sidecars.
// The second of a pair is empty when the system does not say.
using Trashed = QList<QPair<QString, QString>>;
// Turns a JPEG file a quarter clockwise `turns` times (negative: counterclockwise) by
// changing its EXIF orientation, and an XMP one kept beside it. The picture data is not
// decoded or written again, so nothing is lost; programs that ignore the orientation
// tag show the file as before. Other formats are refused.
QString rotate(const QString &path, int turns);
// Moves a file and its sidecars (Ratings::companions) to the trash.
QString moveToTrash(const QString &path, Trashed *kept = nullptr);
// Puts back what moveToTrash() moved. Returns an error, or an empty string.
QString restore(const Trashed &kept);
// True if both names lead to the same existing file.
bool isSameFile(const QString &a, const QString &b);
// A free file name next to the source, in a format that can be written.
QString copySuggestion(const QString &source);
void showInFileManager(const QString &path);
// Centers the image on the page, as large as it fits.
// How a picture is placed on paper: Fit shows all of it, Fill covers the page and
// crops, Custom uses a percentage of its actual size (at 96 pixels per inch).
enum class PrintScale { Fit, Fill, Custom };
void print(const QImage &image, QPrinter *printer, PrintScale scale = PrintScale::Fit,
           int percent = 100);
bool printToPdf(const QImage &image, const QString &destination,
                PrintScale scale = PrintScale::Fit, int percent = 100);

} // namespace FileOps
