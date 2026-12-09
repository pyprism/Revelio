// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "fileops.h"

#include "filefacts.h"
#include "ratings.h"
#include "xmp.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QMutex>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPrinter>
#include <QProcess>
#include <QSaveFile>
#include <QUrl>

#ifdef Q_OS_MACOS
#include <sys/attr.h>
#include <sys/xattr.h>
#include <unistd.h>
#endif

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

// What the file system knows of a file beyond its bytes and dates, which replacing the
// file would lose: on a Mac its creation date (a sort key) and its extended attributes
// (Finder tags and comments, where it was downloaded from). Elsewhere nothing is kept:
// Windows keeps the creation date of a file replaced under its own name by itself.
struct Identity
{
#ifdef Q_OS_MACOS
    timespec created{};
    bool hasCreated = false;
    QList<QPair<QByteArray, QByteArray>> attributes;
#endif
};

Identity identityOf(const QString &path)
{
    Identity identity;
#ifdef Q_OS_MACOS
    const QByteArray name = QFile::encodeName(path);
    attrlist request{};
    request.bitmapcount = ATTR_BIT_MAP_COUNT;
    request.commonattr = ATTR_CMN_CRTIME;
    struct
    {
        u_int32_t length;
        timespec created;
    } __attribute__((aligned(4), packed)) reply{};
    if (getattrlist(name.constData(), &request, &reply, sizeof reply, 0) == 0) {
        identity.created = reply.created;
        identity.hasCreated = true;
    }
    const ssize_t length = listxattr(name.constData(), nullptr, 0, 0);
    if (length > 0) {
        QByteArray names(length, '\0');
        if (listxattr(name.constData(), names.data(), size_t(length), 0) == length) {
            for (const QByteArray &attribute : names.split('\0')) {
                if (attribute.isEmpty())
                    continue;
                const ssize_t size = getxattr(name.constData(), attribute.constData(), nullptr, 0, 0, 0);
                if (size < 0)
                    continue;
                QByteArray value(size, '\0');
                if (getxattr(name.constData(), attribute.constData(), value.data(), size_t(size), 0, 0) == size)
                    identity.attributes.append({attribute, value});
            }
        }
    }
#else
    Q_UNUSED(path)
#endif
    return identity;
}

void restoreIdentity(const QString &path, const Identity &identity)
{
#ifdef Q_OS_MACOS
    const QByteArray name = QFile::encodeName(path);
    for (const auto &[attribute, value] : identity.attributes)
        setxattr(name.constData(), attribute.constData(), value.constData(), size_t(value.size()), 0, 0);
    if (identity.hasCreated) {
        attrlist request{};
        request.bitmapcount = ATTR_BIT_MAP_COUNT;
        request.commonattr = ATTR_CMN_CRTIME;
        timespec created = identity.created;
        setattrlist(name.constData(), &request, &created, sizeof created, 0);
    }
#else
    Q_UNUSED(path) Q_UNUSED(identity)
#endif
}

// Takes a file's sidecars along to its new name. One whose new name is taken stays
// where it is: it may belong to another file.
void carryCompanions(const QStringList &companions, const QString &from, const QString &to, bool copy)
{
    for (const QString &companion : companions) {
        const QString target = Ratings::companionTarget(companion, from, to);
        if (target.isEmpty() || target == companion)
            continue;
        const bool caseOnly = target.compare(companion, Qt::CaseInsensitive) == 0;
        if (!caseOnly && QFileInfo::exists(target))
            continue;
        if (copy)
            QFile::copy(companion, target);
        else
            QFile::rename(companion, target);
    }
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
    const QStringList companions = Ratings::companions(path);
    if (!QFile::rename(path, target))
        return whyFailed(tr("Rename"), path, QFileInfo(path).absolutePath(), true);
    carryCompanions(companions, path, target, false);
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
    carryCompanions(Ratings::companions(path), path, target, true);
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
    const QStringList companions = Ratings::companions(path);
    if (!QFile::rename(path, target))
        return whyFailed(tr("Move"), path, directory, true);
    restoreAttributes(target, modified, permissions);
    carryCompanions(companions, path, target, false);
    if (newPath)
        *newPath = target;
    return {};
}

QImage FileOps::withoutText(const QImage &image)
{
    if (image.isNull() || image.textKeys().isEmpty())
        return image;
    // A view of the same pixels that holds on to them; QImage has no way to drop a key.
    auto *keep = new QImage(image);
    QImage clean(keep->constBits(), keep->width(), keep->height(), int(keep->bytesPerLine()), keep->format(),
                 [](void *info) { delete static_cast<QImage *>(info); }, keep);
    clean.setColorTable(keep->colorTable());
    clean.setColorSpace(keep->colorSpace());
    clean.setDevicePixelRatio(keep->devicePixelRatio());
    clean.setDotsPerMeterX(keep->dotsPerMeterX());
    clean.setDotsPerMeterY(keep->dotsPerMeterY());
    return clean;
}

QString FileOps::save(const QImage &source, const QString &destination)
{
    const QImage image = withoutText(source);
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
    const QStringList companions = Ratings::companions(path);
    if (!QFile::remove(path))
        return whyFailed(tr("Delete"), path, {}, true);
    for (const QString &companion : companions)
        QFile::remove(companion);
    return {};
}

QString FileOps::moveToTrash(const QString &path, Trashed *kept)
{
    const QStringList companions = Ratings::companions(path);
    QString inTrash;
    if (!QFile::moveToTrash(path, &inTrash))
        return tr("%1 could not be moved to the trash.").arg(QDir::toNativeSeparators(path));
    if (kept)
        kept->append({path, inTrash});
    for (const QString &companion : companions) {
        QString where;
        if (QFile::moveToTrash(companion, &where) && kept)
            kept->append({companion, where});
    }
    return {};
}

QString FileOps::restore(const Trashed &kept)
{
    QString failure;
    // Sidecars follow their file in the list; one whose file stays in the trash stays
    // too, or it would give its rating to whatever now has that name.
    bool fileBack = false;
    for (const auto &[original, inTrash] : kept) {
        const bool sidecar = original.endsWith(QStringLiteral(".xmp"), Qt::CaseInsensitive);
        if (sidecar && !fileBack)
            continue;
        bool back = false;
        if (inTrash.isEmpty()) {
            // The system did not say where it went.
        } else if (QFileInfo::exists(original)) {
            if (failure.isEmpty())
                failure = tr("%1 already exists.").arg(QDir::toNativeSeparators(original));
        } else if (QFile::rename(inTrash, original)) {
            back = true;
        } else if (failure.isEmpty()) {
            failure = tr("%1 could not be restored; look for it in the trash.")
                          .arg(QDir::toNativeSeparators(original));
        }
        if (!sidecar)
            fileBack = back;
    }
    return failure;
}

QString FileOps::rotate(const QString &path, int turns)
{
    if (!Ratings::embeds(path))
        return tr("Only JPEG files can be turned without saving the picture again. "
                  "Turn the view and use Save a Copy instead.\n%1").arg(QDir::toNativeSeparators(path));
    const QString error = update(
        path,
        [turns](const QByteArray &before, QString *error) -> QByteArray {
            if (!Xmp::Jpeg::isJpeg(before) || Xmp::Jpeg::imageDataStart(before) < 0) {
                *error = tr("This is not a JPEG file that can be read, so it was left as it is.");
                return {};
            }
            const int orientation = Xmp::turned(Xmp::Jpeg::orientation(before), turns);
            QByteArray after = Xmp::Jpeg::withOrientation(before, orientation);
            if (after.isEmpty()) {
                *error = tr("The file's EXIF data could not be changed, so it was left as it is.");
                return {};
            }
            const QByteArray packet = Xmp::Jpeg::packet(after);
            if (!packet.isEmpty()) {
                const std::optional<QByteArray> turned = Xmp::withOrientation(packet, orientation);
                if (turned && *turned != packet)
                    after = Xmp::Jpeg::withPacket(after, *turned);
            }
            if (after.isEmpty() || !Xmp::Jpeg::samePicture(before, after)
                || Xmp::Jpeg::orientation(after) != orientation) {
                *error = tr("The file could not be turned safely, so it was left as it is.");
                return {};
            }
            return after;
        },
        false);
    if (error.isEmpty())
        FileFacts::forget(path); // its upright size changed, perhaps not its length
    return error;
}

QString FileOps::update(const QString &path,
                        const std::function<QByteArray(const QByteArray &, QString *)> &change,
                        bool keepDate)
{
    constexpr qint64 kLargest = qint64(1) << 30; // read whole; a picture file is far smaller
    // One change at a time, from any thread: each reads the whole file and writes it back,
    // so two at once (a rating and a turn) would lose one of them.
    static QMutex changing;
    const QMutexLocker locker(&changing);
    const QFileInfo link(path);
    const QString target = link.canonicalFilePath(); // the file a link leads to
    const QString shown = QDir::toNativeSeparators(path);
    if (!link.isFile() || target.isEmpty())
        return tr("The file no longer exists.\n%1").arg(shown);
    const QFileInfo info(target);
    if (!info.isWritable())
        return tr("The file is read-only, so it was left as it is.\n%1").arg(shown);
    if (info.size() > kLargest)
        return tr("The file is too large to change.\n%1").arg(shown);
    QFile in(target);
    if (!in.open(QIODevice::ReadOnly))
        return whyFailed(tr("Saving"), target);
    const QByteArray before = in.readAll();
    in.close();
    if (before.size() != info.size())
        return tr("The file could not be read in full, so it was left as it is.\n%1").arg(shown);

    QString error;
    const QByteArray after = change(before, &error);
    if (!error.isEmpty())
        return error;
    if (after.isEmpty() || after == before)
        return {};

    const QDateTime modified = info.lastModified();
    const QFileDevice::Permissions permissions = QFile::permissions(target);
    if (after.size() == before.size()) {
        // Only the bytes that differ: usually a few inside the metadata.
        qsizetype first = 0, last = after.size() - 1;
        while (before.at(first) == after.at(first))
            ++first;
        while (before.at(last) == after.at(last))
            --last;
        QFile out(target);
        if (!out.open(QIODevice::ReadWrite))
            return whyFailed(tr("Saving"), target);
        const qint64 length = last - first + 1;
        if (!out.seek(first) || out.write(after.constData() + first, length) != length || !out.flush())
            return tr("Saving failed: %1\n%2").arg(out.errorString(), shown);
        out.close();
    } else {
        // A new file takes the old one's place in one step, so that a failure leaves the
        // old one whole; what the file system knew of the old one is given to it.
        const Identity identity = identityOf(target);
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly))
            return whyFailed(tr("Saving"), target, info.absolutePath(), true, out.errorString());
        if (out.write(after) != after.size() || !out.commit())
            return tr("Saving failed: %1\n%2").arg(out.errorString(), shown);
        restoreIdentity(target, identity);
        if ((QFile::permissions(target) & ~(QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser))
            != (permissions & ~(QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser)))
            QFile::setPermissions(target, permissions);
    }
    if (keepDate) {
        QFile file(target);
        if (file.open(QIODevice::ReadWrite)) {
            file.setFileTime(modified, QFileDevice::FileModificationTime);
            file.close();
        }
    }
    return {};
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
