// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ratings.h"

#include "extraformats.h"
#include "filefacts.h"
#include "fileops.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QMutex>
#include <QSaveFile>
#include <QSet>
#include <QThreadPool>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Ratings", text);
}

// ---------------------------------------------------------------- sidecar names

const QStringList kSidecarSuffixes{QStringLiteral(".xmp"), QStringLiteral(".XMP")};

// The candidate as it exists on disk, in either letter case, or empty.
QString existing(const QString &candidate)
{
    for (const QString &suffix : kSidecarSuffixes) {
        const QString path = candidate + suffix;
        if (QFileInfo(path).isFile())
            return path;
    }
    return {};
}

QString extensionStyle(const QFileInfo &file) // photo.CR2.xmp, without ".xmp"
{
    return file.absoluteFilePath();
}

QString baseStyle(const QFileInfo &file) // photo.xmp, without ".xmp"
{
    return QDir(file.absolutePath()).filePath(file.completeBaseName());
}

bool isPicture(const QString &suffix)
{
    static const QSet<QString> suffixes = [] {
        QSet<QString> set;
        for (const QByteArray &format : QImageReader::supportedImageFormats())
            set.insert(QString::fromLatin1(format).toLower());
        for (const QString &suffix : ExtraFormats::suffixes())
            set.insert(suffix.toLower());
        return set;
    }();
    return suffixes.contains(suffix.toLower());
}

// A folder's name filter matching exactly this text followed by anything.
QString literalPattern(const QString &text)
{
    QString pattern;
    for (const QChar c : text) {
        if (c == QLatin1Char('[') || c == QLatin1Char('*') || c == QLatin1Char('?'))
            pattern += QLatin1Char('[') + c + QLatin1Char(']');
        else
            pattern += c;
    }
    return pattern + QStringLiteral(".*");
}

// True if another picture with the same name but another extension, which keeps its
// rating in a sidecar too, would claim photo.xmp.
bool sharesBaseName(const QFileInfo &file)
{
    const QDir folder(file.absolutePath());
    const QStringList siblings =
        folder.entryList({literalPattern(file.completeBaseName())}, QDir::Files | QDir::Hidden);
    for (const QString &name : siblings) {
        const QFileInfo sibling(folder.filePath(name));
        if (sibling.fileName() == file.fileName()
            || sibling.completeBaseName().compare(file.completeBaseName(), Qt::CaseInsensitive) != 0)
            continue;
        if (isPicture(sibling.suffix()) && !Ratings::embeds(sibling.filePath()))
            return true;
    }
    return false;
}

// The sidecar the rating is read from: photo.CR2.xmp, else photo.xmp.
QString readableSidecar(const QFileInfo &file)
{
    const QString own = existing(extensionStyle(file));
    return own.isEmpty() ? existing(baseStyle(file)) : own;
}

// ---------------------------------------------------------------- cache

struct Stamp
{
    qint64 modified = -1;
    qint64 size = -1;
    bool operator==(const Stamp &o) const { return modified == o.modified && size == o.size; }
};

Stamp stampOf(const QString &path)
{
    const QFileInfo info(path);
    return info.isFile() ? Stamp{info.lastModified().toMSecsSinceEpoch(), info.size()} : Stamp{};
}

struct Entry
{
    Stamp file;
    QString sidecar;
    Stamp sidecarStamp;
    int rating = 0;
    quint64 generation = 0;
};

QMutex cacheMutex;
QHash<QString, Entry> cache;
QHash<QString, Stamp> ownWrites; // a file's stamp right after Revelio wrote it
QMutex writeMutex; // one write at a time, from the queue or from an undo

void remember(const QString &path, const Entry &entry)
{
    const QMutexLocker locker(&cacheMutex);
    if (cache.size() >= 100000)
        cache.clear();
    cache.insert(path, entry);
}

int readEmbedded(const QString &path)
{
    // The metadata comes before the picture data: the start of the file is enough,
    // unless a large colour profile or preview pushes it further.
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    QByteArray head = file.read(256 * 1024);
    if (Xmp::Jpeg::imageDataStart(head) < 0 && !file.atEnd())
        head += file.read(16 * 1024 * 1024);
    if (const auto stars = Xmp::rating(Xmp::Jpeg::packet(head)))
        return *stars;
    return Xmp::Jpeg::exifRating(head).value_or(0);
}

int readSidecar(const QString &sidecar)
{
    QFile file(sidecar);
    if (sidecar.isEmpty() || file.size() > 8 * 1024 * 1024 || !file.open(QIODevice::ReadOnly))
        return 0;
    return Xmp::rating(file.readAll()).value_or(0);
}

QThreadPool *writer()
{
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool; // lives as long as the program: writes may run late
        p->setMaxThreadCount(1);
        p->setExpiryTimeout(-1);
        return p;
    }();
    return pool;
}

} // namespace

namespace Ratings {

bool embeds(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")
           || suffix == QLatin1String("jpe") || suffix == QLatin1String("jfif");
}

int read(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return 0;
    Entry entry;
    entry.file = stampOf(path);
    if (!embeds(path)) {
        entry.sidecar = readableSidecar(info);
        entry.sidecarStamp = stampOf(entry.sidecar);
    }
    const quint64 generation = FileFacts::generation.load();
    {
        const QMutexLocker locker(&cacheMutex);
        const auto it = cache.constFind(path);
        if (it != cache.cend() && it->file == entry.file && it->sidecar == entry.sidecar
            && it->sidecarStamp == entry.sidecarStamp
            && (FileFacts::generation.load() == 0 || FileFacts::forgottenAt(path) <= it->generation))
            return it->rating;
    }
    entry.rating = embeds(path) ? readEmbedded(path) : readSidecar(entry.sidecar);
    entry.generation = generation;
    remember(path, entry);
    return entry.rating;
}

std::optional<int> known(const QString &path)
{
    const QMutexLocker locker(&cacheMutex);
    const auto it = cache.constFind(path);
    return it == cache.cend() ? std::nullopt : std::optional<int>(it->rating);
}

QString write(const QString &path, int rating)
{
    const QMutexLocker locker(&writeMutex);
    rating = qBound(kRejected, rating, 5);
    const QFileInfo info(path);
    if (!info.isFile())
        return tr("The file no longer exists.\n%1").arg(QDir::toNativeSeparators(path));

    if (embeds(path)) {
        const QString error = FileOps::update(
            path,
            [rating](const QByteArray &before, QString *error) -> QByteArray {
                if (!Xmp::Jpeg::isJpeg(before) || Xmp::Jpeg::imageDataStart(before) < 0) {
                    *error = tr("This is not a JPEG file that can be read, so it was left as it is.");
                    return {};
                }
                const QByteArray old = Xmp::Jpeg::packet(before);
                const std::optional<QByteArray> packet = Xmp::withRating(old, rating);
                if (!packet) {
                    *error = tr("The file's XMP metadata could not be understood, so it was left as it is.");
                    return {};
                }
                QByteArray after = before;
                if (!old.isEmpty() || !packet->isEmpty()) {
                    after = Xmp::Jpeg::withPacket(before, *packet);
                    if (after.isEmpty()) {
                        *error = tr("The file's metadata could not be changed safely (it is too large, "
                                    "or the file holds more pictures), so it was left as it is.");
                        return {};
                    }
                }
                after = Xmp::Jpeg::withExifRating(after, rating);
                // Checked before anything is written: the picture is untouched, and the
                // rating reads back.
                if (!Xmp::Jpeg::samePicture(before, after)
                    || Xmp::rating(Xmp::Jpeg::packet(after)).value_or(0) != rating) {
                    *error = tr("The rating could not be written safely, so the file was left as it is.");
                    return {};
                }
                return after;
            },
            true);
        if (!error.isEmpty())
            return error;
        {
            const QMutexLocker cacheLocker(&cacheMutex);
            if (ownWrites.size() >= 10000)
                ownWrites.clear(); // only the latest matter: those of files on screen
            ownWrites.insert(info.absoluteFilePath(), stampOf(path));
        }
        FileFacts::forget(path); // same size and date: nothing else would notice
        Entry entry;
        entry.file = stampOf(path);
        entry.rating = rating;
        entry.generation = FileFacts::generation.load();
        remember(path, entry);
        return {};
    }

    const QString sidecar = sidecarPath(path);
    if (QFileInfo(sidecar).isFile()) {
        bool empty = false;
        const QString error = FileOps::update(
            sidecar,
            [rating, &empty](const QByteArray &before, QString *error) -> QByteArray {
                if (before.trimmed().isEmpty())
                    return rating == 0 ? QByteArray() : Xmp::sidecar(rating);
                const std::optional<QByteArray> packet = Xmp::withRating(before, rating);
                if (!packet) {
                    *error = tr("The sidecar file could not be understood, so it was left as it is.");
                    return {};
                }
                empty = rating == 0 && Xmp::isEmpty(*packet);
                return empty ? QByteArray() : *packet;
            },
            false);
        if (!error.isEmpty())
            return error;
        if (empty)
            QFile::remove(sidecar); // it held only the rating
    } else if (rating != 0) {
        QSaveFile out(sidecar);
        if (!out.open(QIODevice::WriteOnly) || out.write(Xmp::sidecar(rating)) < 0 || !out.commit())
            return tr("The rating could not be saved next to the file: %1\n%2")
                .arg(out.errorString(), QDir::toNativeSeparators(sidecar));
    }
    Entry entry;
    entry.file = stampOf(path);
    entry.sidecar = readableSidecar(info);
    entry.sidecarStamp = stampOf(entry.sidecar);
    entry.rating = entry.sidecar.isEmpty() ? 0 : rating;
    entry.generation = FileFacts::generation.load();
    remember(path, entry);
    return {};
}

void queue(std::function<void()> work)
{
    // A rating asked for is written before the program ends, not dropped with the queue.
    static const bool waitsAtQuit = qApp && QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] {
        waitForWrites();
    });
    Q_UNUSED(waitsAtQuit)
    writer()->start(std::move(work));
}

void waitForWrites()
{
    writer()->waitForDone();
}

bool isOwnWrite(const QString &path, const QDateTime &modified, qint64 size)
{
    const QMutexLocker locker(&cacheMutex);
    const auto it = ownWrites.constFind(QFileInfo(path).absoluteFilePath());
    return it != ownWrites.cend() && *it == Stamp{modified.toMSecsSinceEpoch(), size};
}

QString sidecarPath(const QString &path)
{
    if (embeds(path))
        return {};
    const QFileInfo file(path);
    const QString found = readableSidecar(file);
    if (!found.isEmpty())
        return found;
    return (sharesBaseName(file) ? extensionStyle(file) : baseStyle(file)) + QStringLiteral(".xmp");
}

QStringList companions(const QString &path)
{
    const QFileInfo file(path);
    QStringList list;
    const QString own = existing(extensionStyle(file));
    if (!own.isEmpty())
        list << own;
    if (!embeds(path)) {
        const QString shared = existing(baseStyle(file));
        if (!shared.isEmpty() && !sharesBaseName(file))
            list << shared;
    }
    return list;
}

QString companionTarget(const QString &companion, const QString &from, const QString &to)
{
    const QFileInfo source(from), target(to);
    const QString name = QFileInfo(companion).fileName();
    const QString suffix = name.right(4); // ".xmp" in its own letter case
    if (name.compare(source.fileName() + suffix, Qt::CaseInsensitive) == 0)
        return target.absoluteFilePath() + suffix;
    if (name.compare(source.completeBaseName() + suffix, Qt::CaseInsensitive) == 0)
        return QDir(target.absolutePath()).filePath(target.completeBaseName() + suffix);
    return {};
}

} // namespace Ratings
