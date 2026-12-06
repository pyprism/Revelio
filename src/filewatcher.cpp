// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "filewatcher.h"

#include <QFileSystemWatcher>

FileWatcher::FileWatcher(QObject *parent)
    : QObject(parent)
    , m_watcher(new QFileSystemWatcher)
{
    m_watcher->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_watcher, &QObject::deleteLater);
    // Emitted on the watcher's thread, received on this one.
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &FileWatcher::folderChanged);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, &FileWatcher::fileChanged);
    m_thread.setObjectName(QStringLiteral("FileWatcher"));
    m_thread.start(QThread::LowPriority);
}

FileWatcher::~FileWatcher()
{
    m_thread.quit();
    m_thread.wait();
}

void FileWatcher::setFolders(const QStringList &folders)
{
    QMetaObject::invokeMethod(m_watcher, [this, watcher = m_watcher, folders] {
        if (!watcher->directories().isEmpty())
            watcher->removePaths(watcher->directories());
        if (!folders.isEmpty()) {
            watcher->addPaths(folders);
            emit foldersWatched(folders); // queued to this object's thread
        }
    });
}

void FileWatcher::addFolders(const QStringList &folders)
{
    if (folders.isEmpty())
        return;
    QMetaObject::invokeMethod(m_watcher, [watcher = m_watcher, folders] { watcher->addPaths(folders); });
}

void FileWatcher::setFile(const QString &path)
{
    QMetaObject::invokeMethod(m_watcher, [this, watcher = m_watcher, path] {
        const QStringList files = watcher->files();
        if (files == QStringList{path} || (path.isEmpty() && files.isEmpty()))
            return; // already watched (a file replaced in place drops out of the list)
        if (!files.isEmpty())
            watcher->removePaths(files);
        if (!path.isEmpty() && watcher->addPath(path))
            emit fileWatched(path); // queued to this object's thread
    });
}
