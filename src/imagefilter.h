// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QDate>
#include <QDialog>
#include <QStringList>

#include <atomic>

// Conditions for which files of a folder are shown. Empty conditions allow
// everything. Checking some of them reads the start of each file.
struct ImageFilter
{
    enum class Shape { Any, Landscape, Portrait, Square };

    QString name;               // part of the file name
    QStringList extensions;     // lower case, without the dot
    QDate modifiedFrom, modifiedTo;
    QDate capturedFrom, capturedTo; // EXIF date, falls back to the modified date
    int minWidth = 0, maxWidth = 0;   // 0 = no limit
    int minHeight = 0, maxHeight = 0;
    Shape shape = Shape::Any;
    qint64 minBytes = 0, maxBytes = 0;
    QString camera;             // part of the make and model

    bool isEmpty() const;
    bool matches(const QString &path) const;
    QString describe() const;   // one line, for the status bar and tooltips
    QString toText() const;     // for saved searches
    static ImageFilter fromText(const QString &text);
};

// The files that match. Stops early (returning what it has) if `stop` is set.
QStringList filterFiles(const QStringList &files, const ImageFilter &filter,
                        const std::atomic_bool *stop = nullptr);

// Edits a filter, and keeps named searches.
class FilterDialog : public QDialog
{
    Q_OBJECT
public:
    FilterDialog(const ImageFilter &current, bool subfolders, QWidget *parent = nullptr);
    ~FilterDialog() override;
    ImageFilter filter() const;
    bool includeSubfolders() const;

private:
    void load(const ImageFilter &filter);
    struct Widgets;
    Widgets *w;
};
