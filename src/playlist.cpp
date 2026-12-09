// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "playlist.h"

#include "extraformats.h"
#include "metadata.h"

#include <QCollator>
#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QImageReader>
#include <QLocale>
#include <QRandomGenerator>
#include <QSet>

#include <QMutex>

#include <algorithm>


namespace {
QMutex &disabledLock()
{
    static QMutex lock;
    return lock;
}
QSet<QByteArray> &disabledSet()
{
    static QSet<QByteArray> set;
    return set;
}
}

void Playlist::setDisabledFormats(const QSet<QByteArray> &suffixes)
{
    const QMutexLocker locker(&disabledLock());
    disabledSet() = suffixes;
}

QSet<QByteArray> Playlist::disabledFormats()
{
    const QMutexLocker locker(&disabledLock());
    return disabledSet();
}

bool Playlist::isSupported(const QString &path)
{
    static const QSet<QByteArray> formats = [] {
        const auto list = QImageReader::supportedImageFormats();
        return QSet<QByteArray>(list.begin(), list.end());
    }();
    const QByteArray suffix = QFileInfo(path).suffix().toLower().toLatin1();
    if (!formats.contains(suffix) && !ExtraFormats::isExtraSuffix(QString::fromLatin1(suffix)))
        return false;
    const QMutexLocker locker(&disabledLock());
    return !disabledSet().contains(suffix);
}

QStringList Playlist::scanDirectory(const QString &directory, SortKey key, bool descending)
{
    ScanOptions options;
    options.key = key;
    options.descending = descending;
    return scanDirectory(directory, options);
}

QStringList Playlist::scanDirectory(const QString &directory, const ScanOptions &options)
{
    QDir::Filters filters = QDir::Files;
    if (options.hidden)
        filters |= QDir::Hidden;
    // Symbolic links to directories are not followed, which rules out cycles.
    QDirIterator iterator(directory, filters,
                          options.recursive ? QDirIterator::Subdirectories
                                            : QDirIterator::NoIteratorFlags);
    QStringList files;
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        if (isSupported(path))
            files << QFileInfo(path).absoluteFilePath();
    }
    sort(files, options.key, options.descending);
    return files;
}

void Playlist::sort(QStringList &files, SortKey key, bool descending)
{
    // The "C" locale ignores numeric mode, so fall back to English there.
    QLocale locale;
    if (locale.language() == QLocale::C)
        locale = QLocale(QLocale::English, QLocale::UnitedStates);
    QCollator collator(locale);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    struct Entry { QString path; QString name; QString group; qint64 value; };
    QList<Entry> entries;
    entries.reserve(files.size());
    for (const QString &path : std::as_const(files)) {
        const QFileInfo info(path);
        Entry entry{path, info.fileName(), QString(), 0};
        switch (key) {
        case SortKey::Name:
            break;
        case SortKey::Modified:
            entry.value = info.lastModified().toMSecsSinceEpoch();
            break;
        case SortKey::Size:
            entry.value = info.size();
            break;
        case SortKey::Created:
            entry.value = info.birthTime().toMSecsSinceEpoch();
            break;
        case SortKey::Dimensions: {
            const QSize size = ExtraFormats::pictureSize(path);
            entry.value = qint64(size.width()) * size.height();
            break;
        }
        case SortKey::Type:
            entry.group = info.suffix().toLower();
            break;
        case SortKey::Captured: {
            // The EXIF date, or the modified date for files without one.
            const QDateTime taken = readExifSummary(path).captured;
            entry.value = (taken.isValid() ? taken : info.lastModified()).toMSecsSinceEpoch();
            break;
        }
        }
        entries.append(entry);
    }

    std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
        if (a.value != b.value)
            return a.value < b.value;
        if (a.group != b.group)
            return a.group < b.group;
        const int byName = collator.compare(a.name, b.name);
        return byName != 0 ? byName < 0 : a.path < b.path;
    });
    if (descending)
        std::reverse(entries.begin(), entries.end());

    files.clear();
    for (const Entry &entry : std::as_const(entries))
        files << entry.path;
}

void Playlist::set(const QStringList &files, const QString &current)
{
    m_all = files;
    applyFilter(current);
}

void Playlist::setFilter(const QString &text)
{
    const QString keep = current();
    m_filter = text;
    applyFilter(keep);
}

void Playlist::applyFilter(const QString &current)
{
    if (m_filter.isEmpty()) {
        m_files = m_all;
    } else {
        m_files.clear();
        for (const QString &path : std::as_const(m_all)) {
            if (QFileInfo(path).fileName().contains(m_filter, Qt::CaseInsensitive))
                m_files << path;
        }
    }
    m_index = m_files.isEmpty() ? -1 : qMax(0, int(m_files.indexOf(current)));
}

void Playlist::clear()
{
    // The name filter is the user's choice (and saved), so it outlives the files.
    set({});
}

QString Playlist::current() const
{
    return m_index < 0 ? QString() : m_files.at(m_index);
}

int Playlist::neighbor(int delta) const
{
    const int n = m_files.size();
    if (n == 0)
        return -1;
    if (!m_wraps)
        return qBound(0, m_index + delta, n - 1);
    return (m_index + delta % n + n) % n;
}

QString Playlist::peek(int delta) const
{
    const int index = neighbor(delta);
    return index < 0 ? QString() : m_files.at(index);
}

void Playlist::step(int delta)
{
    m_index = neighbor(delta);
}

void Playlist::first()
{
    m_index = m_files.isEmpty() ? -1 : 0;
}

void Playlist::last()
{
    m_index = m_files.size() - 1;
}

void Playlist::random()
{
    const int n = m_files.size();
    if (n > 1) // never repeat the current file
        m_index = (m_index + 1 + int(QRandomGenerator::global()->bounded(n - 1))) % n;
}

bool Playlist::select(int index)
{
    if (index < 0 || index >= m_files.size())
        return false;
    m_index = index;
    return true;
}

bool Playlist::select(const QString &path)
{
    return select(int(m_files.indexOf(path)));
}

void Playlist::removeCurrent()
{
    remove(current());
}

void Playlist::remove(const QString &path)
{
    m_all.removeOne(path);
    const int at = int(m_files.indexOf(path));
    if (at < 0)
        return;
    m_files.removeAt(at);
    if (at < m_index)
        --m_index;
    // The last file went: the first comes next when browsing wraps, else the new last.
    if (m_index >= m_files.size())
        m_index = m_files.isEmpty() ? -1 : m_wraps ? 0 : int(m_files.size()) - 1;
}

void Playlist::rename(const QString &from, const QString &to)
{
    for (QStringList *list : {&m_all, &m_files}) {
        const int at = int(list->indexOf(from));
        if (at >= 0)
            (*list)[at] = to;
    }
}
