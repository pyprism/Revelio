// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "settingsio.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX // keep std::min and std::max usable
#endif
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <sys/sysctl.h>
#include <sys/types.h>
#else
#include <unistd.h>
#endif

namespace SettingsIO {

namespace {
// Settings that describe this computer's windows, not the user's choices. Programs
// to run are local too: an imported file must not choose what Revelio starts. Case is
// ignored, as the Windows registry ignores it.
bool isLocal(const QString &key)
{
    const auto is = [&key](QLatin1String name) { return key.compare(name, Qt::CaseInsensitive) == 0; };
    return key.startsWith(QLatin1String("window/"), Qt::CaseInsensitive)
           || key.startsWith(QLatin1String("external/"), Qt::CaseInsensitive)
           || is(QLatin1String("session/last")) || is(QLatin1String("lastFolder"))
           || is(QLatin1String("lastTarget"));
}
}

bool usePortableStorage(bool forced)
{
    QDir base(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    // Inside Revelio.app/Contents/MacOS: the folder that holds the bundle.
    if (base.absolutePath().contains(QStringLiteral(".app/Contents/"))) {
        base.cdUp();
        base.cdUp();
        base.cdUp();
    }
#endif
    if (!forced && !base.exists(QStringLiteral("revelio.portable")))
        return false;
    const QString data = base.filePath(QStringLiteral("revelio-data"));
    QDir().mkpath(data);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, data);
    return true;
}

QString exportSettings(const QString &path)
{
    QSettings source;
    {
        QSettings target(path, QSettings::IniFormat);
        target.clear();
        const QStringList keys = source.allKeys();
        for (const QString &key : keys) {
            if (!isLocal(key))
                target.setValue(key, source.value(key));
        }
        target.sync();
        if (target.status() != QSettings::NoError)
            return QObject::tr("The settings could not be written to %1.")
                .arg(QDir::toNativeSeparators(path));
    }
    return {};
}

QString importSettings(const QString &path)
{
    if (!QFileInfo(path).isFile())
        return QObject::tr("%1 is not a file.").arg(QDir::toNativeSeparators(path));
    QSettings source(path, QSettings::IniFormat);
    if (source.status() != QSettings::NoError)
        return QObject::tr("%1 is not a settings file.").arg(QDir::toNativeSeparators(path));
    const QStringList keys = source.allKeys();
    if (keys.isEmpty())
        return QObject::tr("The file contains no settings.");
    QSettings target;
    for (const QString &key : keys) {
        if (!isLocal(key))
            target.setValue(key, source.value(key));
    }
    target.sync();
    return {};
}

qint64 physicalMemory()
{
#if defined(Q_OS_WIN)
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? qint64(status.ullTotalPhys) : 0;
#elif defined(Q_OS_MACOS)
    int64_t bytes = 0;
    size_t size = sizeof(bytes);
    return sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0 ? qint64(bytes) : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && pageSize > 0 ? qint64(pages) * pageSize : 0;
#endif
}

} // namespace SettingsIO
