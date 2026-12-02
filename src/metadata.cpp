// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "metadata.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMimeDatabase>

#include <numeric>

#ifdef Q_OS_MACOS
#include <sys/mman.h>
#endif

#ifdef REVELIO_HAVE_EXIV2
#include <exiv2/exiv2.hpp>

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
    explicit FileBytes(const QString &path)
    {
        constexpr qint64 kMaximum = 128 * 1024 * 1024; // larger files are not parsed
        QFile file(path);
        const qint64 size = file.size();
        if (size <= 0 || size > kMaximum || !file.open(QIODevice::ReadOnly))
            return;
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
    Exiv2::XmpParser::initialize();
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
    rows.append({tr("Bits per pixel"), QString::number(result.image.depth())});
    if (result.pageCount > 1)
        rows.append({tr("Pages"), QString::number(result.pageCount)});
    if (result.image.colorSpace().isValid())
        rows.append({tr("Color profile"), tr("Embedded, shown as sRGB")});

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
    } catch (const std::exception &) {
    }
#else
    Q_UNUSED(path)
#endif
    return std::nullopt;
}
