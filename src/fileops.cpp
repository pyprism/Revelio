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
#include <QPainter>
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
        return tr("The file could not be renamed.");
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
    if (!QFile::copy(path, target))
        return tr("The file could not be copied.");
    QFile copy(target);
    if (copy.open(QIODevice::ReadWrite)) {
        copy.setFileTime(QFileInfo(path).lastModified(), QFileDevice::FileModificationTime);
        copy.close();
    }
    if (newPath)
        *newPath = target;
    return {};
}

QString FileOps::moveTo(const QString &path, const QString &directory, QString *newPath)
{
    if (QFileInfo(path).absolutePath() == QDir(directory).absolutePath())
        return tr("The file is already in that folder.");
    const QString target = freeName(directory, QFileInfo(path).fileName());
    // QFile::rename falls back to copy and delete across volumes.
    if (!QFile::rename(path, target))
        return tr("The file could not be moved.");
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
        return file.errorString();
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
    return QFile::remove(path) ? QString() : tr("The file could not be deleted.");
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

void FileOps::print(const QImage &image, QPrinter *printer)
{
    QPainter painter(printer);
    const QRect page = painter.viewport();
    const QSize size = image.size().scaled(page.size(), Qt::KeepAspectRatio);
    painter.drawImage(QRect(QPoint((page.width() - size.width()) / 2,
                                   (page.height() - size.height()) / 2), size), image);
}

bool FileOps::printToPdf(const QImage &image, const QString &destination)
{
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(destination);
    print(image, &printer);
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
