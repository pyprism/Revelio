// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "filewatcher.h"

#include <QFileSystemWatcher>

FileWatcher::FileWatcher(QObject *parent)
    : QObject(parent)
{
    m_thread.setObjectName(QStringLiteral("FileWatcher"));
    m_thread.start(QThread::LowPriority);
    // The watcher is made on its own thread, not made here and moved: on Windows it
    // installs a native event filter in the event loop of the thread that makes it, and
    // removes it from the loop of the thread that deletes it. Made here and deleted
    // there, it left this thread's loop calling a deleted filter.
    QObject context;
    context.moveToThread(&m_thread);
    QMetaObject::invokeMethod(&context, [this, &context, home = thread()] {
        m_watcher = new QFileSystemWatcher;
        context.moveToThread(home); // back, so that it is deleted where it lives
    }, Qt::BlockingQueuedConnection);
    connect(&m_thread, &QThread::finished, m_watcher, &QObject::deleteLater);
    // Emitted on the watcher's thread, received on this one.
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &FileWatcher::folderChanged);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, &FileWatcher::fileChanged);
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
