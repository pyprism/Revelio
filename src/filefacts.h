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
        {
            const QMutexLocker locker(&m_mutex);
            const auto it = m_entries.constFind(path);
            if (it != m_entries.cend() && it->stamp == stamp)
                return it->value;
        }
        ++FileFacts::reads;
        T fact = read();
        const QMutexLocker locker(&m_mutex);
        if (m_entries.size() >= kLimit)
            m_entries.clear();
        m_entries.insert(path, {stamp, fact});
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
    };
    QMutex m_mutex;
    QHash<QString, Entry> m_entries;
};
