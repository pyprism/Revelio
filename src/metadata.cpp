// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "metadata.h"

#include "filefacts.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QFileInfo>
#include <QImage>
#include <QLocale>
#include <QMimeDatabase>
#include <QSaveFile>

#include <cstring>
#include <numeric>

#ifdef Q_OS_MACOS
#include <sys/mman.h>
#endif

#ifdef REVELIO_HAVE_EXIV2
#include <exiv2/exiv2.hpp>

#include <mutex>
#include <sstream>
#endif

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Metadata", text);
}

#ifdef REVELIO_HAVE_EXIV2
// The whole file, read rather than memory mapped: a file that is truncated or
// whose drive disappears then yields a short read, not a fatal signal. Passing
// bytes also avoids narrow paths, which would break non-ASCII names on Windows.
// On macOS the buffer has its own mapping, because the allocator would keep a
// freed block of this size inside the process.
class FileBytes
{
public:
    // `limit` > 0 reads only the start of the file, enough for the EXIF block of most
    // JPEG files, which is cheap when many files are looked at.
    explicit FileBytes(const QString &path, qint64 limit = 0)
    {
        constexpr qint64 kMaximum = 128 * 1024 * 1024; // larger files are not parsed
        QFile file(path);
        qint64 size = file.size();
        if (size <= 0 || (limit <= 0 && size > kMaximum) || !file.open(QIODevice::ReadOnly))
            return;
        if (limit > 0)
            size = qMin(size, limit);
#ifdef Q_OS_MACOS
        void *memory = mmap(nullptr, size_t(size), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON,
                            -1, 0);
        if (memory == MAP_FAILED)
            return;
        m_data = static_cast<char *>(memory);
        m_capacity = size_t(size);
#else
        m_buffer.resize(size);
        m_data = m_buffer.data();
#endif
        const qint64 read = file.read(m_data, size);
        m_size = read > 0 ? size_t(read) : 0;
    }
    ~FileBytes()
    {
#ifdef Q_OS_MACOS
        if (m_data)
            munmap(m_data, m_capacity);
#endif
    }
    FileBytes(const FileBytes &) = delete;
    FileBytes &operator=(const FileBytes &) = delete;

    bool isEmpty() const { return m_size == 0; }
    size_t size() const { return m_size; }
    const Exiv2::byte *data() const { return reinterpret_cast<const Exiv2::byte *>(m_data); }

private:
    char *m_data = nullptr;
    size_t m_size = 0;
#ifdef Q_OS_MACOS
    size_t m_capacity = 0;
#else
    QByteArray m_buffer;
#endif
};

template <typename Data>
void appendTags(MetadataRows &rows, const Data &data, const Exiv2::ExifData *exif)
{
    constexpr int kMaximumRows = 400;
    for (const auto &datum : data) {
        if (rows.size() >= kMaximumRows)
            return;
        // Binary blobs are of no use as text.
        if (datum.size() > 512 || datum.key().find("MakerNote") != std::string::npos)
            continue;
        std::ostringstream value;
        datum.write(value, exif);
        QString label = QString::fromStdString(datum.tagLabel());
        if (label.isEmpty())
            label = QString::fromStdString(datum.key());
        rows.append({label, QString::fromStdString(value.str()).trimmed()});
    }
}

void appendEmbedded(MetadataRows &rows, const QString &path)
{
    try {
        const FileBytes bytes(path);
        if (bytes.isEmpty())
            return;
        auto image = Exiv2::ImageFactory::open(bytes.data(), bytes.size());
        if (!image.get())
            return;
        image->readMetadata();
        const Exiv2::ExifData &exif = image->exifData();
        for (const auto &datum : exif) {
            if (datum.groupName() == "GPSInfo") {
                rows.append({tr("Location"), tr("This file contains GPS position data.")});
                break;
            }
        }
        appendTags(rows, exif, &exif);
        appendTags(rows, image->iptcData(), nullptr);
        appendTags(rows, image->xmpData(), nullptr);
    } catch (const std::exception &) {
        // Unsupported or damaged metadata: show what Qt knows and nothing more.
    }
}
#endif

} // namespace

void initializeMetadata()
{
#ifdef REVELIO_HAVE_EXIV2
    Exiv2::LogMsg::setLevel(Exiv2::LogMsg::mute);
    // Several threads parse metadata at once (the loader, thumbnails, sorting). The XMP
    // parser registers namespaces in shared tables, which is safe only behind a lock.
    static std::recursive_mutex xmpMutex;
    Exiv2::XmpParser::initialize(
        [](void *data, bool lock) {
            auto *mutex = static_cast<std::recursive_mutex *>(data);
            if (lock)
                mutex->lock();
            else
                mutex->unlock();
        },
        &xmpMutex);
#endif
}

MetadataRows readMetadata(const LoadResult &result)
{
    const QFileInfo info(result.path);
    const QLocale locale;

    MetadataRows rows;
    rows.append({tr("Name"), info.fileName()});
    rows.append({tr("Folder"), QDir::toNativeSeparators(info.absolutePath())});
    if (!info.exists() || !info.isFile())
        return rows;
    rows.append({tr("File size"), locale.formattedDataSize(info.size())});
    rows.append({tr("Type"),
                 QMimeDatabase().mimeTypeForFile(info, QMimeDatabase::MatchContent).name()});
    rows.append({tr("Modified"), locale.toString(info.lastModified(), QLocale::ShortFormat)});

    const QSize size = result.size();
    if (size.isEmpty())
        return rows;
    rows.append({tr("Dimensions"),
                 QStringLiteral("%1 × %2").arg(size.width()).arg(size.height())});
    const int divisor = std::gcd(size.width(), size.height());
    rows.append({tr("Aspect ratio"),
                 QStringLiteral("%1:%2").arg(size.width() / divisor).arg(size.height() / divisor)});
    if (result.image.isNull())
        return rows;

    rows.append({tr("Megapixels"),
                 locale.toString(size.width() * double(size.height()) / 1e6, 'f', 1)});
    // The file's pixel format, from before any conversion for display.
    const QPixelFormat pixels = result.sourceFormat != QImage::Format_Invalid
                                    ? QImage::toPixelFormat(result.sourceFormat)
                                    : result.image.pixelFormat();
    rows.append({tr("Bits per pixel"), QString::number(pixels.bitsPerPixel())});
    {
        // Decided by the pixel format, not by looking at the pixels.
        int channels = 3;
        if (pixels.colorModel() == QPixelFormat::Grayscale)
            channels = 1;
        else if (pixels.colorModel() == QPixelFormat::CMYK)
            channels = 4;
        // From the image, not the format: a palette with transparency has alpha, which
        // its pixel format does not say. A converted image kept alpha exactly when it had it.
        if (result.image.hasAlphaChannel())
            ++channels;
        rows.append({tr("Channels"), QString::number(channels)});
    }
    if (result.pageCount > 1)
        rows.append({tr("Pages"), QString::number(result.pageCount)});
    if (!result.profileName.isEmpty()) {
        rows.append({tr("Color profile"),
                     result.profileApplied
                         ? tr("%1 (converted to sRGB for display)").arg(result.profileName)
                         : ImageLoader::colorManagement()
                               ? result.profileName
                               : tr("%1 (not applied: color management is off)").arg(result.profileName)});
    }

#ifdef REVELIO_HAVE_EXIV2
    appendEmbedded(rows, result.path);
#else
    const QStringList keys = result.image.textKeys();
    for (const QString &key : keys) {
        if (!key.isEmpty())
            rows.append({key, result.image.text(key)});
    }
#endif
    return rows;
}

bool canCopyMetadata()
{
#ifdef REVELIO_HAVE_EXIV2
    return true;
#else
    return false;
#endif
}

QString copyMetadata(const QString &source, const QString &target, const QSize &newSize)
{
#ifdef REVELIO_HAVE_EXIV2
    try {
        const FileBytes from(source);
        if (from.isEmpty())
            return tr("The original file could not be read.");
        auto original = Exiv2::ImageFactory::open(from.data(), from.size());
        if (!original.get())
            return tr("The original file has no metadata that can be read.");
        original->readMetadata();

        QFile file(target);
        if (!file.open(QIODevice::ReadOnly))
            return tr("The new file could not be read.");
        const QByteArray written = file.readAll();
        file.close();
        auto copy = Exiv2::ImageFactory::open(reinterpret_cast<const Exiv2::byte *>(written.constData()),
                                              size_t(written.size()));
        if (!copy.get())
            return tr("This file format cannot hold metadata.");
        copy->readMetadata();
        copy->setExifData(original->exifData());
        copy->setIptcData(original->iptcData());
        copy->setXmpData(original->xmpData());

        Exiv2::ExifData &exif = copy->exifData();
        exif["Exif.Image.Orientation"] = uint16_t(1);
        for (const char *key : {"Exif.Photo.PixelXDimension", "Exif.Photo.PixelYDimension"}) {
            const auto it = exif.findKey(Exiv2::ExifKey(key));
            if (it != exif.end())
                exif.erase(it);
        }
        if (newSize.isValid()) {
            exif["Exif.Photo.PixelXDimension"] = uint32_t(newSize.width());
            exif["Exif.Photo.PixelYDimension"] = uint32_t(newSize.height());
        }
        Exiv2::ExifThumb(exif).erase(); // the preview still shows the old picture
        // XMP can hold an orientation of its own; the pixels are upright now.
        Exiv2::XmpData &xmp = copy->xmpData();
        const auto xmpOrientation = xmp.findKey(Exiv2::XmpKey("Xmp.tiff.Orientation"));
        if (xmpOrientation != xmp.end())
            xmp.erase(xmpOrientation);
        copy->writeMetadata();

        Exiv2::BasicIo &io = copy->io();
        const Exiv2::byte *bytes = io.mmap();
        if (!bytes)
            return tr("The metadata could not be prepared.");
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly)) {
            io.munmap();
            return out.errorString();
        }
        out.write(reinterpret_cast<const char *>(bytes), qint64(io.size()));
        io.munmap();
        return out.commit() ? QString() : out.errorString();
    } catch (const std::exception &error) {
        return tr("The metadata could not be copied: %1").arg(QString::fromUtf8(error.what()));
    }
#else
    Q_UNUSED(source) Q_UNUSED(target) Q_UNUSED(newSize)
    return tr("This build of Revelio cannot copy metadata.");
#endif
}

namespace {
// XMP is plain text inside the file, so a position in it is found without a reader for it:
// exif:GPSLatitude as an element or as an attribute, "51,30.5N" (degrees, minutes, direction).
bool xmpHasPosition(const void *data, size_t size)
{
    return QByteArrayView(static_cast<const char *>(data), qsizetype(size)).contains("GPSLatitude");
}

std::optional<std::pair<double, double>> xmpPosition(const void *data, size_t size)
{
    const QByteArray text(static_cast<const char *>(data), qsizetype(size));
    auto axis = [&text](const char *name) -> std::optional<double> {
        static const QRegularExpression value(QStringLiteral("^[\\s]*([0-9.,]+)([NSEWnsew]?)"));
        const qsizetype at = text.indexOf(name);
        if (at < 0)
            return std::nullopt;
        qsizetype from = at + qsizetype(std::strlen(name));
        if (from >= text.size() || (text.at(from) != '>' && text.at(from) != '='))
            return std::nullopt;
        ++from;
        if (from < text.size() && (text.at(from) == '"' || text.at(from) == '\''))
            ++from;
        const QRegularExpressionMatch match = value.match(QString::fromLatin1(text.mid(from, 40)));
        if (!match.hasMatch())
            return std::nullopt;
        double degrees = 0, scale = 1;
        for (const QString &part : match.captured(1).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            bool ok = false;
            const double number = part.toDouble(&ok);
            if (!ok || scale > 3600)
                return std::nullopt;
            degrees += number / scale;
            scale *= 60;
        }
        const QString direction = match.captured(2).toUpper();
        return direction == QLatin1String("S") || direction == QLatin1String("W") ? -degrees : degrees;
    };
    const auto latitude = axis("GPSLatitude"), longitude = axis("GPSLongitude");
    if (latitude && longitude)
        return std::make_pair(*latitude, *longitude);
    return std::nullopt;
}
} // namespace

namespace {
ExifSummary readExifSummaryFromFile(const QString &path)
{
    ExifSummary summary;
#ifdef REVELIO_HAVE_EXIV2
    const FileBytes bytes(path, 2 * 1024 * 1024); // a large profile can come before the EXIF block
    if (bytes.isEmpty())
        return summary;
    try {
        auto image = Exiv2::ImageFactory::open(bytes.data(), bytes.size());
        if (!image.get())
            return summary;
        image->readMetadata();
        const Exiv2::ExifData &exif = image->exifData();
        auto text = [&exif](const char *key) {
            const auto it = exif.findKey(Exiv2::ExifKey(key));
            return it == exif.end() ? QString() : QString::fromStdString(it->toString()).trimmed();
        };
        for (const char *key : {"Exif.Photo.DateTimeOriginal", "Exif.Image.DateTime"}) {
            const QDateTime when = QDateTime::fromString(text(key), QStringLiteral("yyyy:MM:dd HH:mm:ss"));
            if (when.isValid()) {
                summary.captured = when;
                break;
            }
        }
        summary.camera = (text("Exif.Image.Make") + QLatin1Char(' ') + text("Exif.Image.Model")).trimmed();
        summary.lens = text("Exif.Photo.LensModel");
        summary.hasGps = exif.findKey(Exiv2::ExifKey("Exif.GPSInfo.GPSLatitude")) != exif.end()
                         || xmpHasPosition(bytes.data(), bytes.size());
    } catch (const std::exception &) {
    }
#else
    Q_UNUSED(path)
#endif
    return summary;
}
} // namespace

ExifSummary readExifSummary(const QString &path)
{
    static FileFactCache<ExifSummary> summaries;
    return summaries.value(path, [&path] { return readExifSummaryFromFile(path); });
}

std::optional<std::pair<double, double>> gpsPosition(const QString &path)
{
#ifdef REVELIO_HAVE_EXIV2
    const FileBytes bytes(path);
    if (bytes.isEmpty())
        return std::nullopt;
    try {
        auto image = Exiv2::ImageFactory::open(bytes.data(), bytes.size());
        if (!image.get())
            return std::nullopt;
        image->readMetadata();
        const Exiv2::ExifData &exif = image->exifData();
        auto axis = [&exif](const char *value, const char *reference, const char *negative)
            -> std::optional<double> {
            const auto it = exif.findKey(Exiv2::ExifKey(value));
            const auto ref = exif.findKey(Exiv2::ExifKey(reference));
            if (it == exif.end() || ref == exif.end() || it->count() < 3)
                return std::nullopt;
            double degrees = 0;
            double scale = 1;
            for (int i = 0; i < 3; ++i, scale *= 60) {
                const Exiv2::Rational part = it->toRational(i);
                if (part.second == 0)
                    return std::nullopt;
                degrees += double(part.first) / part.second / scale;
            }
            return ref->toString() == negative ? -degrees : degrees;
        };
        const auto latitude = axis("Exif.GPSInfo.GPSLatitude", "Exif.GPSInfo.GPSLatitudeRef", "S");
        const auto longitude =
            axis("Exif.GPSInfo.GPSLongitude", "Exif.GPSInfo.GPSLongitudeRef", "W");
        if (latitude && longitude)
            return std::make_pair(*latitude, *longitude);
        // Not in the EXIF block: XMP may hold it (a build of Exiv2 without XMP does not read it).
        return xmpPosition(bytes.data(), bytes.size());
    } catch (const std::exception &) {
    }
#else
    Q_UNUSED(path)
#endif
    return std::nullopt;
}
