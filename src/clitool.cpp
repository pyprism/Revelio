// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "clitool.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

namespace CommandLineTool {

QString target()
{
#if defined(Q_OS_MACOS)
    const QString dir = QCoreApplication::applicationDirPath(); // .../Revelio.app/Contents/MacOS
    if (!dir.endsWith(QLatin1String(".app/Contents/MacOS")))
        return {};
    const QString script = QDir::cleanPath(dir + QStringLiteral("/../Resources/revelio"));
    return QFileInfo(script).isExecutable() ? script : QString();
#elif defined(Q_OS_LINUX)
    const QString image = qEnvironmentVariable("APPIMAGE"); // set by the AppImage runtime
    return QFileInfo(image).isFile() ? image : QString();
#else
    return {};
#endif
}

QString link()
{
#ifdef Q_OS_MACOS
    return QStringLiteral("/usr/local/bin/revelio");
#else
    return QDir::homePath() + QStringLiteral("/.local/bin/revelio");
#endif
}

bool isInstalled()
{
    const QString from = target();
    const QFileInfo info(link());
    return !from.isEmpty() && info.isSymLink()
           && QFileInfo(info.symLinkTarget()).canonicalFilePath() == QFileInfo(from).canonicalFilePath();
}

QString install()
{
    const QString from = target();
    if (from.isEmpty())
        return QCoreApplication::translate("CommandLineTool", "This copy of Revelio has no command to install.");
    const QString to = link();
    const QFileInfo existing(to);
    if (existing.exists() && !existing.isSymLink())
        return QCoreApplication::translate("CommandLineTool", "%1 already exists and is not a link, so it was left alone.")
            .arg(QDir::toNativeSeparators(to));
    // A link of an earlier copy is replaced.
    QDir().mkpath(existing.absolutePath());
    if ((!existing.isSymLink() || QFile::remove(to)) && QFile::link(from, to))
        return {};
#ifdef Q_OS_MACOS
    // /usr/local/bin belongs to an administrator: macOS asks for the password.
    auto literal = [](QString text) -> QString {
        text.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('"'), QLatin1String("\\\""));
        return QLatin1Char('"') + text + QLatin1Char('"');
    };
    const QString script = QStringLiteral("do shell script \"mkdir -p /usr/local/bin && ln -sf \" & quoted form of %1"
                                          " & \" \" & quoted form of %2 with administrator privileges")
                               .arg(literal(from), literal(to));
    QProcess osascript;
    osascript.start(QStringLiteral("/usr/bin/osascript"), {QStringLiteral("-e"), script});
    osascript.waitForFinished(-1);
    if (osascript.exitStatus() == QProcess::NormalExit && osascript.exitCode() == 0 && isInstalled())
        return {};
    const QString detail = QString::fromUtf8(osascript.readAllStandardError()).trimmed();
    if (detail.contains(QLatin1String("(-128)")))
        return QCoreApplication::translate("CommandLineTool", "The command was not installed.");
    return QCoreApplication::translate("CommandLineTool", "The command could not be installed: %1").arg(detail);
#else
    return QCoreApplication::translate("CommandLineTool", "%1 could not be created.").arg(QDir::toNativeSeparators(to));
#endif
}

bool linkFolderIsOnPath()
{
    const QDir folder = QFileInfo(link()).absoluteDir();
    const QStringList entries = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const QString &entry : entries) {
        if (QDir(entry) == folder)
            return true;
    }
    return false;
}

} // namespace CommandLineTool
