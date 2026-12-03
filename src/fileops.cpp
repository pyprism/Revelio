// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "fileops.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPrinter>
#include <QProcess>
#include <QSaveFile>
#include <QUrl>

#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#endif

namespace {
QString tr(const char *text)
{
    return QCoreApplication::translate("FileOps", text);
}

// Looks at what is wrong after an operation failed, so that the message says
// "no permission" or "folder missing" rather than only "failed".
QString whyFailed(const QString &what, const QString &path, const QString &targetFolder = {},
                  bool changesSourceFolder = false, const QString &detail = {})
{
    const QFileInfo file(path);
    const QString name = QDir::toNativeSeparators(path);
    if (!file.exists())
        return tr("%1: the file no longer exists.\n%2").arg(what, name);
    if (!file.isReadable())
        return tr("%1: you do not have permission to read this file.\n%2").arg(what, name);
    if (changesSourceFolder && !QFileInfo(file.absolutePath()).isWritable())
        return tr("%1: you do not have permission to change the folder this file is in.\n%2")
            .arg(what, QDir::toNativeSeparators(file.absolutePath()));
    if (!targetFolder.isEmpty()) {
        const QFileInfo folder(targetFolder);
        const QString shown = QDir::toNativeSeparators(targetFolder);
        if (!folder.exists())
            return tr("%1: the folder does not exist.\n%2").arg(what, shown);
        if (!folder.isWritable())
            return tr("%1: you do not have permission to write to that folder.\n%2").arg(what, shown);
    }
    return detail.isEmpty() ? tr("%1 failed.\n%2").arg(what, name)
                            : tr("%1 failed: %2\n%3").arg(what, detail, name);
}

// Gives a copy the date and permissions of its original. The date of a read-only
// file can only be set while it is made writable for the moment.
void restoreAttributes(const QString &path, const QDateTime &modified, QFileDevice::Permissions permissions)
{
    // The "user" flags say what this process may do (root may write anything). Setting
    // them would change the owner's bits, so only the file's own bits are restored.
    const QFileDevice::Permissions user = QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser;
    const QFileDevice::Permissions own = permissions & ~user;
    QFile file(path);
    if (QFileInfo(path).lastModified() != modified) {
        file.setPermissions(own | QFileDevice::WriteOwner);
        if (file.open(QIODevice::ReadWrite)) {
            file.setFileTime(modified, QFileDevice::FileModificationTime);
            file.close();
        }
    }
    if ((file.permissions() & ~user) != own)
        file.setPermissions(own);
}
}

QString FileOps::rename(const QString &path, const QString &newName, QString *newPath)
{
    if (newName.isEmpty() || newName.contains('/') || newName.contains(QDir::separator())
        || newName == "." || newName == "..")
        return tr("That is not a valid file name.");
    const QString target = QFileInfo(path).dir().filePath(newName);
    if (target == path)
        return {};
    // Allow changing only the letter case on case-insensitive file systems.
    const bool caseOnly = target.compare(path, Qt::CaseInsensitive) == 0;
    if (!caseOnly && QFileInfo::exists(target))
        return tr("A file with that name already exists.");
    if (!QFile::rename(path, target))
        return whyFailed(tr("Rename"), path, QFileInfo(path).absolutePath(), true);
    if (newPath)
        *newPath = target;
    return {};
}

QString FileOps::freeName(const QString &directory, const QString &fileName)
{
    const QDir dir(directory);
    const QFileInfo info(fileName);
    const QString suffix = info.suffix().isEmpty() ? QString() : '.' + info.suffix();
    QString candidate = fileName;
    for (int i = 1; QFileInfo::exists(dir.filePath(candidate)); ++i)
        candidate = QStringLiteral("%1 (%2)%3").arg(info.completeBaseName()).arg(i).arg(suffix);
    return dir.filePath(candidate);
}

QString FileOps::copyTo(const QString &path, const QString &directory, QString *newPath)
{
    const QString target = freeName(directory, QFileInfo(path).fileName());
    const QDateTime modified = QFileInfo(path).lastModified();
    const QFileDevice::Permissions permissions = QFile::permissions(path);
    if (!QFile::copy(path, target))
        return whyFailed(tr("Copy"), path, directory);
    restoreAttributes(target, modified, permissions);
    if (newPath)
        *newPath = target;
    return {};
}

QString FileOps::moveTo(const QString &path, const QString &directory, QString *newPath)
{
    if (QFileInfo(path).absolutePath() == QDir(directory).absolutePath())
        return tr("The file is already in that folder.");
    const QString target = freeName(directory, QFileInfo(path).fileName());
    const QDateTime modified = QFileInfo(path).lastModified();
    const QFileDevice::Permissions permissions = QFile::permissions(path);
    // QFile::rename falls back to copy and delete across volumes, and with some
    // versions of Qt the new file then has a new date.
    if (!QFile::rename(path, target))
        return whyFailed(tr("Move"), path, directory, true);
    restoreAttributes(target, modified, permissions);
    if (newPath)
        *newPath = target;
    return {};
}

QString FileOps::save(const QImage &image, const QString &destination)
{
    QByteArray format = QFileInfo(destination).suffix().toLower().toLatin1();
    if (format.isEmpty() || !QImageWriter::supportedImageFormats().contains(format))
        return tr("Cannot write that file format.");
    QSaveFile file(destination);
    if (!file.open(QIODevice::WriteOnly))
    {
        const QFileInfo folder(QFileInfo(destination).absolutePath());
        const QString shown = QDir::toNativeSeparators(folder.absoluteFilePath());
        if (!folder.exists())
            return tr("Save: the folder does not exist.\n%1").arg(shown);
        if (!folder.isWritable())
            return tr("Save: you do not have permission to write to that folder.\n%1").arg(shown);
        return tr("Save failed: %1\n%2").arg(file.errorString(), QDir::toNativeSeparators(destination));
    }
    QImageWriter writer(&file, format);
    writer.setQuality(95);
    if (!writer.write(image)) {
        file.cancelWriting();
        return writer.errorString();
    }
    return file.commit() ? QString() : file.errorString();
}

QString FileOps::permanentlyDelete(const QString &path)
{
    return QFile::remove(path) ? QString() : whyFailed(tr("Delete"), path, {}, true);
}

void FileOps::showInFileManager(const QString &path)
{
#if defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path});
#elif defined(Q_OS_WIN)
    QProcess process;
    process.setProgram(QStringLiteral("explorer.exe"));
    process.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(path)));
    process.startDetached();
#else
#ifdef Q_OS_LINUX
    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.FileManager1"),
        QStringLiteral("/org/freedesktop/FileManager1"),
        QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowItems"));
    message << QStringList{QUrl::fromLocalFile(path).toString()} << QString();
    if (QDBusConnection::sessionBus().call(message).type() != QDBusMessage::ErrorMessage)
        return;
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

namespace {
void drawScaled(QPainter &painter, const QImage &image, FileOps::PrintScale scale, int percent,
                int dpi)
{
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRect page = painter.viewport();
    QSize size;
    switch (scale) {
    case FileOps::PrintScale::Fit:
        size = image.size().scaled(page.size(), Qt::KeepAspectRatio);
        break;
    case FileOps::PrintScale::Fill:
        size = image.size().scaled(page.size(), Qt::KeepAspectRatioByExpanding);
        break;
    case FileOps::PrintScale::Custom: {
        const double factor = dpi / 96.0 * qBound(1, percent, 1000) / 100.0;
        size = QSize(qMax(1, int(image.width() * factor)), qMax(1, int(image.height() * factor)));
        break;
    }
    }
    // Centered; what does not fit on the page is cut off.
    painter.setClipRect(page);
    painter.drawImage(QRect(QPoint((page.width() - size.width()) / 2,
                                   (page.height() - size.height()) / 2), size), image);
}
}

void FileOps::print(const QImage &image, QPrinter *printer, PrintScale scale, int percent)
{
    QPainter painter(printer);
    drawScaled(painter, image, scale, percent, printer->resolution());
}

// Writes the PDF itself, without a printer: no printer driver or spooler is asked.
bool FileOps::printToPdf(const QImage &image, const QString &destination, PrintScale scale,
                         int percent)
{
    QPdfWriter writer(destination);
    writer.setResolution(300);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageOrientation(image.width() > image.height() ? QPageLayout::Landscape
                                                              : QPageLayout::Portrait);
    {
        QPainter painter(&writer);
        drawScaled(painter, image, scale, percent, writer.resolution());
    }
    return QFileInfo(destination).size() > 0;
}

bool FileOps::isSameFile(const QString &a, const QString &b)
{
    const QFileInfo first(a), second(b);
    if (!first.exists() || !second.exists())
        return false;
    // QFileInfo compares what the file system considers one file, including
    // links and, where names ignore it, a different letter case.
    return first == second || first.canonicalFilePath() == second.canonicalFilePath();
}

QString FileOps::copySuggestion(const QString &source)
{
    const QFileInfo info(source);
    QString name = info.fileName();
    // GIF, SVG and others can be read but not written.
    if (!QImageWriter::supportedImageFormats().contains(info.suffix().toLower().toLatin1()))
        name = info.completeBaseName() + QStringLiteral(".png");
    return freeName(info.absolutePath(), name);
}
