// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QString>

#include <atomic>

namespace FileFacts {
// How many times a fact was read from a file rather than remembered (for tests).
inline std::atomic<int> reads{0};

// Files changed in a way their date and size do not show: an edit of the same length
// whose date was kept. Each cache reads such a file again. Safe to use from any thread.
inline QMutex forgottenMutex;
inline QHash<QString, quint64> forgotten; // path: the generation it was forgotten at
inline std::atomic<quint64> generation{0};

inline void forget(const QString &path)
{
    const QMutexLocker locker(&forgottenMutex);
    if (forgotten.size() >= 100000)
        forgotten.clear(); // entries made before this are then trusted again; rare
    forgotten.insert(path, ++generation);
}

inline quint64 forgottenAt(const QString &path)
{
    const QMutexLocker locker(&forgottenMutex);
    return forgotten.value(path, 0);
}
} // namespace FileFacts

// Facts that take reading a file to learn (its picture size, its EXIF date), kept
// while the file's modification time and size stay the same. Sorting, filtering and
// the folder watcher's rescans then read each file once. Safe to use from any thread.
template <typename T>
class FileFactCache
{
public:
    template <typename Read>
    T value(const QString &path, Read read)
    {
        const QFileInfo info(path);
        if (!info.isFile())
            return read();
        const Stamp stamp{info.lastModified().toMSecsSinceEpoch(), info.size()};
        // Taken before reading, so that a file forgotten during the read is read again.
        const quint64 generation = FileFacts::generation.load();
        {
            const QMutexLocker locker(&m_mutex);
            const auto it = m_entries.constFind(path);
            if (it != m_entries.cend() && it->stamp == stamp
                && (FileFacts::generation.load() == 0 || FileFacts::forgottenAt(path) <= it->generation))
                return it->value;
        }
        ++FileFacts::reads;
        T fact = read();
        const QMutexLocker locker(&m_mutex);
        if (m_entries.size() >= kLimit)
            m_entries.clear();
        m_entries.insert(path, {stamp, fact, generation});
        return fact;
    }

private:
    static constexpr int kLimit = 100000;
    struct Stamp
    {
        qint64 modified = 0;
        qint64 size = 0;
        bool operator==(const Stamp &other) const
        {
            return modified == other.modified && size == other.size;
        }
    };
    struct Entry
    {
        Stamp stamp;
        T value;
        quint64 generation = 0; // FileFacts::generation when it was read
    };
    QMutex m_mutex;
    QHash<QString, Entry> m_entries;
};
