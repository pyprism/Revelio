// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QObject>
#include <QStringList>
#include <QThread>

class QFileSystemWatcher;

// Watches the folders being browsed and the file on screen, from a thread of its own.
// Changing what is watched can block: on macOS it restarts an FSEvents stream, which
// now and then takes over 100 ms, and the file on screen changes with every Next.
class FileWatcher : public QObject
{
    Q_OBJECT
public:
    explicit FileWatcher(QObject *parent = nullptr);
    ~FileWatcher() override;

    // These return at once; the watcher's thread does the work.
    // In place of the folders watched so far; foldersWatched() follows, as for setFile().
    void setFolders(const QStringList &folders);
    void addFolders(const QStringList &folders);
    // The one file watched; empty: none. fileWatched() follows once it is: a change made
    // before then is not reported, so compare the file with what was read of it.
    void setFile(const QString &path);

signals:
    void folderChanged();
    void fileChanged();
    void fileWatched(const QString &path);
    void foldersWatched(const QStringList &folders);

private:
    QThread m_thread;
    QFileSystemWatcher *m_watcher = nullptr; // made in m_thread, and lives there
};
