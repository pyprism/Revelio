// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QImage>
#include <QString>

class QPrinter;

// File operations. Each returns an empty string on success, otherwise a
// message for the user. Nothing here ever overwrites an existing file
// unless the caller says so.
namespace FileOps {

QString rename(const QString &path, const QString &newName, QString *newPath = nullptr);
QString copyTo(const QString &path, const QString &directory, QString *newPath = nullptr);
QString moveTo(const QString &path, const QString &directory, QString *newPath = nullptr);
// "photo.jpg" becomes "photo (1).jpg" if the directory already has it.
QString freeName(const QString &directory, const QString &fileName);
// Writes atomically; the destination is untouched if encoding fails.
QString save(const QImage &image, const QString &destination);
QString permanentlyDelete(const QString &path);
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
