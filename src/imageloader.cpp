// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageloader.h"

#include "extraformats.h"
#include "metadata.h"

#include <QColorSpace>

#include <atomic>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSvgRenderer>

#ifdef Q_OS_MACOS
#include <sys/mman.h>
#endif

namespace {
std::atomic_bool &colorManagedFlag()
{
    static std::atomic_bool flag{true};
    return flag;
}
bool colorManaged()
{
    return colorManagedFlag();
}
std::atomic<ImageLoader::DecodeObserver> decodeObserver{nullptr};
}

void ImageLoader::setDecodeObserver(DecodeObserver observer)
{
    decodeObserver = observer;
}

void ImageLoader::setColorManagement(bool enabled)
{
    colorManagedFlag() = enabled;
}

bool ImageLoader::colorManagement()
{
    return colorManagedFlag();
}

namespace {

// The macOS allocator keeps large freed blocks in the process. Giving big
// images their own mapping returns the memory as soon as the image is dropped.
// The reader decodes into this buffer when size and format match.
QImage mappedImage(const QSize &size, QImage::Format format)
{
#ifdef Q_OS_MACOS
    constexpr qint64 kThreshold = 1024 * 1024;
    if (size.isEmpty() || format == QImage::Format_Invalid || format == QImage::Format_Indexed8
        || format == QImage::Format_Mono || format == QImage::Format_MonoLSB)
        return {};
    const qint64 depth = QImage::toPixelFormat(format).bitsPerPixel();
    const qint64 stride = (size.width() * depth + 31) / 32 * 4;
    const qint64 bytes = stride * size.height();
    // Respect the same limit as QImageReader.
    if (bytes < kThreshold || bytes > qint64(QImageReader::allocationLimit()) * 1024 * 1024)
        return {};
    void *memory = mmap(nullptr, size_t(bytes), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON,
                        -1, 0);
    if (memory == MAP_FAILED)
        return {};
    struct Mapping { void *memory; size_t bytes; };
    return QImage(static_cast<uchar *>(memory), size.width(), size.height(), stride, format,
                  [](void *info) {
                      auto *mapping = static_cast<Mapping *>(info);
                      munmap(mapping->memory, mapping->bytes);
                      delete mapping;
                  },
                  new Mapping{memory, size_t(bytes)});
#else
    Q_UNUSED(size)
    Q_UNUSED(format)
    return {};
#endif
}

// Applies the EXIF orientation: mirror and flip first, then a quarter turn,
// which is the order Qt itself uses.
QImage oriented(const QImage &source, QImageIOHandler::Transformations orientation)
{
    const bool quarter = orientation & QImageIOHandler::TransformationRotate90;
    const bool mirror = orientation & QImageIOHandler::TransformationMirror;
    const bool flip = orientation & QImageIOHandler::TransformationFlip;
    const QSize size = quarter ? source.size().transposed() : source.size();

    const QImage::Format format = source.format();
    const bool paintable = format == QImage::Format_RGB32 || format == QImage::Format_ARGB32
                           || format == QImage::Format_ARGB32_Premultiplied
                           || format == QImage::Format_Grayscale8;
    QImage result = paintable ? mappedImage(size, format) : QImage();
    if (result.isNull()) {
        QTransform transform;
        if (quarter)
            transform.rotate(90);
        transform.scale(mirror ? -1 : 1, flip ? -1 : 1);
        return source.transformed(transform);
    }
    result.setColorSpace(source.colorSpace());
    result.setDotsPerMeterX(quarter ? source.dotsPerMeterY() : source.dotsPerMeterX());
    result.setDotsPerMeterY(quarter ? source.dotsPerMeterX() : source.dotsPerMeterY());
    const QStringList keys = source.textKeys();
    for (const QString &key : keys)
        result.setText(key, source.text(key));
    QPainter painter(&result);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.translate(size.width() / 2.0, size.height() / 2.0);
    if (quarter)
        painter.rotate(90);
    painter.scale(mirror ? -1 : 1, flip ? -1 : 1);
    painter.drawImage(QPointF(-source.width() / 2.0, -source.height() / 2.0), source);
    return result;
}

} // namespace

QSize LoadResult::size() const
{
    if (svg)
        return svg->defaultSize();
    return fullSize.isEmpty() ? image.size() : fullSize;
}

bool LoadResult::isReduced() const
{
    return !image.isNull() && image.width() < size().width();
}

ImageLoader::ImageLoader(QObject *parent)
    : QObject(parent)
    , m_cache(192 * 1024)
{
    qRegisterMetaType<LoadResult>();
    m_pool.setMaxThreadCount(1);
}

ImageLoader::~ImageLoader()
{
    cancel();
    m_pool.waitForDone();
}

void ImageLoader::cancel()
{
    ++m_generation;
    m_pool.clear(); // drop queued requests; a running decode is discarded on arrival
}

void ImageLoader::clearCache()
{
    ++m_epoch; // decodes still running must not refill the cache
    m_cache.clear();
}

void ImageLoader::setCacheLimit(int megabytes)
{
    m_cache.setMaxCost(qMax(0, megabytes) * 1024);
}

QString ImageLoader::cacheKey(const QString &path, const QSize &bound, int page)
{
    const QFileInfo info(path);
    return QStringLiteral("%1|%2|%3|%4x%5|%6")
        .arg(path)
        .arg(info.lastModified().toMSecsSinceEpoch())
        .arg(info.size())
        .arg(bound.width())
        .arg(bound.height())
        .arg(page);
}

void ImageLoader::store(const QString &key, const LoadResult &result)
{
    if (!result.error.isEmpty() || result.animated || result.svg)
        return;
    // QCache refuses entries larger than its limit, which is what we want.
    m_cache.insert(key, new LoadResult(result), int(result.image.sizeInBytes() / 1024) + 1);
}

void ImageLoader::load(const QString &path, const QSize &bound, int page, bool withMetadata)
{
    cancel();
    const quint64 generation = m_generation;
    const quint64 epoch = m_epoch;
    const QString key = cacheKey(path, bound, page);

    if (const LoadResult *cached = m_cache.object(key)) {
        const LoadResult result = *cached;
        QMetaObject::invokeMethod(this, [this, result, generation] {
            if (generation == m_generation)
                emit loaded(result);
        }, Qt::QueuedConnection);
        return;
    }

    m_pool.start([this, path, bound, page, key, generation, epoch, withMetadata] {
        const LoadResult result = decode(path, bound, page, withMetadata);
        QMetaObject::invokeMethod(this, [this, result, key, generation, epoch, withMetadata] {
            // A result without metadata must not later stand in for a complete one.
            if (epoch == m_epoch && withMetadata)
                store(key, result);
            if (generation == m_generation)
                emit loaded(result);
        }, Qt::QueuedConnection);
    }, 1);
}

void ImageLoader::preload(const QStringList &paths, const QSize &bound)
{
    const quint64 epoch = m_epoch;
    for (const QString &path : paths) {
        const QString key = cacheKey(path, bound, 0);
        if (m_cache.contains(key))
            continue;
        m_pool.start([this, path, bound, key, epoch] {
            const LoadResult result = decode(path, bound, 0);
            QMetaObject::invokeMethod(this, [this, result, key, epoch] {
                if (epoch == m_epoch)
                    store(key, result);
            }, Qt::QueuedConnection);
        }, 0);
    }
}

LoadResult ImageLoader::decode(const QString &path, const QSize &bound, int page, bool withMetadata)
{
    const DecodeObserver observer = decodeObserver.load(std::memory_order_relaxed);
    if (observer)
        observer(path, bound, false);
    struct Finish
    {
        DecodeObserver observer;
        const QString &path;
        const QSize &bound;
        ~Finish()
        {
            if (observer)
                observer(path, bound, true);
        }
    } finish{observer, path, bound};
    LoadResult result;
    result.path = path;

    const QFileInfo info(path);
    if (!info.exists()) {
        result.error = tr("File not found.");
        result.metadata = readMetadata(result);
        return result;
    }
    if (!info.isFile() || !info.isReadable()) {
        result.error = tr("File cannot be read.");
        result.metadata = readMetadata(result);
        return result;
    }

    // Formats Qt has no reader for: the system, libraries, or our own readers.
    if (ExtraFormats::isExtra(path)) {
        QString problem;
        QSize full;
        QImage image = ExtraFormats::read(path, bound, &full, &problem);
        result.format = info.suffix().toLower().toLatin1();
        if (image.isNull()) {
            result.error = problem.isEmpty() ? tr("This image could not be read.") : problem;
        } else {
            result.image = image;
            result.fullSize = full.isValid() ? full : image.size();
        }
        result.metadata = withMetadata ? readMetadata(result) : MetadataRows();
        return result;
    }

    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    result.format = reader.format();

    if (result.format == "svg" || result.format == "svgz") {
        auto renderer = std::shared_ptr<QSvgRenderer>(
            new QSvgRenderer(path), [](QSvgRenderer *r) { r->deleteLater(); });
        if (!renderer->isValid() || renderer->defaultSize().isEmpty()) {
            result.error = tr("Invalid SVG file.");
        } else {
            if (QCoreApplication::instance())
                renderer->moveToThread(QCoreApplication::instance()->thread());
            result.svg = std::move(renderer);
        }
        result.metadata = readMetadata(result);
        return result;
    }

    // imageCount() is 0 when unknown, so only a definite single frame is static.
    result.animated = reader.supportsAnimation() && reader.imageCount() != 1;
    if (!result.animated) {
        result.pageCount = qMax(1, reader.imageCount());
        result.page = qBound(0, page, result.pageCount - 1);
        if (result.page > 0)
            reader.jumpToImage(result.page);
    }

    // The stored size and the scaled size are both before orientation is applied.
    const QSize stored = reader.size();
    const QImageIOHandler::Transformations orientation = reader.transformation(); // from EXIF
    const bool rotated = orientation & QImageIOHandler::TransformationRotate90;
    QSize scaleAfter;
    if (stored.isValid()) {
        result.fullSize = rotated ? stored.transposed() : stored;
        if (!bound.isEmpty() && !result.animated
            && (result.fullSize.width() > bound.width()
                || result.fullSize.height() > bound.height())) {
            const QSize limit = rotated ? bound.transposed() : bound;
            const QSize target = stored.scaled(limit, Qt::KeepAspectRatio).expandedTo({1, 1});
            // Where the decoder cannot scale, it would decode everything into a
            // buffer of its own. Decode into ours instead and scale afterwards.
            if (reader.supportsOption(QImageIOHandler::ScaledSize))
                reader.setScaledSize(target);
            else
                scaleAfter = target;
        }
    }

    // Scaled decodes allocate inside the format plugin, so only full ones are mapped.
    if (!result.animated && stored.isValid() && !reader.scaledSize().isValid())
        result.image = mappedImage(stored, reader.imageFormat());

    if (!reader.read(&result.image)) {
        result.error = reader.errorString();
        result.image = QImage();
    } else {
        if (scaleAfter.isValid())
            result.image = result.image.scaled(scaleAfter, Qt::IgnoreAspectRatio,
                                               Qt::SmoothTransformation);
        if (orientation != QImageIOHandler::TransformationNone)
            result.image = oriented(result.image, orientation);
        if (result.fullSize.isEmpty())
            result.fullSize = result.image.size();
        // Convert embedded color profiles to sRGB for display.
        const QColorSpace srgb(QColorSpace::SRgb);
        if (result.image.colorSpace().isValid()) {
            const QColorSpace space = result.image.colorSpace();
            result.profileName = space.description().isEmpty() ? QStringLiteral("embedded profile")
                                                               : space.description();
            if (colorManaged() && space != srgb) {
                result.image.convertToColorSpace(srgb);
                result.profileApplied = true;
            }
        }
    }
    if (withMetadata)
        result.metadata = readMetadata(result);
    return result;
}
