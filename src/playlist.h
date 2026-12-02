// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QString>
#include <QStringList>

enum class SortKey { Name, Modified, Size, Created, Dimensions, Type };

struct ScanOptions
{
    SortKey key = SortKey::Name;
    bool descending = false;
    bool recursive = false;
    bool hidden = false;
};

// Ordered list of image files with a current position.
class Playlist
{
public:
    static QStringList scanDirectory(const QString &directory, SortKey key, bool descending);
    static QStringList scanDirectory(const QString &directory, const ScanOptions &options);
    static void sort(QStringList &files, SortKey key, bool descending);
    static bool isSupported(const QString &path);

    void set(const QStringList &files, const QString &current = QString());
    void clear();
    // Shows only files whose name contains the text. An empty text shows all.
    void setFilter(const QString &text);
    QString filter() const { return m_filter; }
    void setWraps(bool wraps) { m_wraps = wraps; }

    bool isEmpty() const { return m_files.isEmpty(); }
    int count() const { return m_files.size(); }
    int index() const { return m_index; }
    QStringList files() const { return m_files; }     // after filtering
    QStringList allFiles() const { return m_all; }
    QString current() const;
    QString peek(int delta) const; // neighbor without moving

    void next() { step(1); }
    void previous() { step(-1); }
    void first();
    void last();
    void random();
    bool select(int index);
    bool select(const QString &path);
    void removeCurrent(); // the following file becomes current
    void remove(const QString &path);
    void rename(const QString &from, const QString &to);

private:
    void step(int delta);
    int neighbor(int delta) const;
    void applyFilter(const QString &current);

    QStringList m_all;
    QStringList m_files;
    QString m_filter;
    int m_index = -1;
    bool m_wraps = true;
};
