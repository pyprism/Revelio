// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "clitool.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

#include <filesystem>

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
    // Set by the AppImage runtime, and inherited by everything it starts: so it counts only
    // when this very program runs from inside that AppImage.
    const QString image = qEnvironmentVariable("APPIMAGE");
    const QString root = QDir::cleanPath(qEnvironmentVariable("APPDIR"));
    if (!QFileInfo(image).isFile() || root.isEmpty() || root == QLatin1String("/"))
        return {};
    const QString self = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    const QString inside = QFileInfo(root).canonicalFilePath();
    return !inside.isEmpty() && self.startsWith(inside + QLatin1Char('/')) ? image : QString();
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

namespace {
// A link that leads to a copy of Revelio: the one an earlier install made.
bool isOurs(const QFileInfo &existing)
{
    const QString target = existing.symLinkTarget();
    const QString name = QFileInfo(target).fileName();
    return target.contains(QLatin1String("/Revelio.app/")) // the script in the bundle
           || (name.startsWith(QLatin1String("revelio"), Qt::CaseInsensitive)
               && name.endsWith(QLatin1String(".AppImage"), Qt::CaseInsensitive));
}
} // namespace

QString install(const QString &from, const QString &to, bool *notCreated)
{
    if (notCreated)
        *notCreated = false;
    const QFileInfo existing(to);
    if (existing.isSymLink() && !isOurs(existing))
        return QCoreApplication::translate("CommandLineTool", "%1 is a link to %2, which is not Revelio, so it was left alone.")
            .arg(QDir::toNativeSeparators(to), QDir::toNativeSeparators(existing.symLinkTarget()));
    if (existing.exists() && !existing.isSymLink())
        return QCoreApplication::translate("CommandLineTool", "%1 already exists and is not a link, so it was left alone.")
            .arg(QDir::toNativeSeparators(to));
    // The new link is made beside the old one and renamed over it: a failure cannot leave
    // the user with no command at all.
    QDir().mkpath(existing.absolutePath());
    const QString temporary = to + QStringLiteral(".new");
    QFile::remove(temporary);
    if (QFile::link(from, temporary)) {
        std::error_code error;
        std::filesystem::rename(temporary.toStdString(), to.toStdString(), error);
        if (!error)
            return {};
        QFile::remove(temporary);
    }
    if (notCreated)
        *notCreated = true;
    return QCoreApplication::translate("CommandLineTool", "%1 could not be created.").arg(QDir::toNativeSeparators(to));
}

QString install()
{
    const QString from = target();
    if (from.isEmpty())
        return QCoreApplication::translate("CommandLineTool", "This copy of Revelio has no command to install.");
    const QString to = link();
    bool notCreated = false;
    const QString problem = install(from, to, &notCreated);
    if (problem.isEmpty() || !notCreated)
        return problem;
#ifdef Q_OS_MACOS
    // /usr/local/bin belongs to an administrator: macOS asks for the password.
    auto literal = [](QString text) -> QString {
        text.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('"'), QLatin1String("\\\""));
        return QLatin1Char('"') + text + QLatin1Char('"');
    };
    const QString script = QStringLiteral("do shell script \"mkdir -p /usr/local/bin && ln -sf \" & quoted form of %1"
                                          " & \" \" & quoted form of %2 with administrator privileges")
                               .arg(literal(from), literal(to));
    // The password prompt can stay up as long as the user likes: the window goes on
    // painting meanwhile, instead of the program waiting with its event loop stopped.
    QProcess osascript;
    QEventLoop waiting;
    QObject::connect(&osascript, &QProcess::finished, &waiting, &QEventLoop::quit);
    QObject::connect(&osascript, &QProcess::errorOccurred, &waiting, &QEventLoop::quit);
    osascript.start(QStringLiteral("/usr/bin/osascript"), {QStringLiteral("-e"), script});
    if (osascript.state() != QProcess::NotRunning)
        waiting.exec();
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
