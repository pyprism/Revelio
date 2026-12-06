// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageloader.h"

#include "colorvision.h"
#include "extraformats.h"
#include "metadata.h"

#include <QColorSpace>

#include <atomic>
#include <optional>
#include <utility>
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

// The launch's early decode (decodeAhead). Used on the main thread only.
struct Ahead
{
    QString path;
    QSize bound;
    std::optional<LoadResult> result; // once it has finished
    ImageLoader *waiting = nullptr;   // a load() that took it over before it finished
    quint64 generation = 0;           // that load()'s
    quint64 epoch = 0;
};
Ahead &ahead()
{
    static Ahead state;
    return state;
}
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

// A reduced image is only ever painted, never saved, so 8 bits a channel is all it
// needs. Full-size images keep their depth: edits are saved from them.
void toDisplayFormat(LoadResult &result)
{
    QImage &image = result.image;
    switch (image.format()) {
    case QImage::Format_Invalid:
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_Grayscale8:
        return;
    default:
        break;
    }
    if (!result.isReduced())
        return;
    result.sourceFormat = image.format();
    image = image.convertToFormat(image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                          : QImage::Format_RGB32);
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
    qRegisterMetaType<MetadataRows>();
    m_pool.setMaxThreadCount(1);
    m_preloadPool.setMaxThreadCount(1);
    m_preloadPool.setThreadPriority(QThread::LowPriority);
    m_metadataPool.setMaxThreadCount(1);
    m_displayPool.setMaxThreadCount(1);
}

ImageLoader::~ImageLoader()
{
    if (ahead().waiting == this)
        ahead() = Ahead();
    cancel();
    ++m_metadataGeneration;
    m_metadataPool.clear();
    ++m_displayGeneration;
    m_displayPool.clear();
    m_pool.waitForDone();
    m_preloadPool.waitForDone();
    m_metadataPool.waitForDone();
    m_displayPool.waitForDone();
}

void ImageLoader::cancel()
{
    ++m_generation;
    m_awaitFile.clear();
    // Drop queued requests; a running decode is discarded on arrival. The caller
    // preloads again for wherever it has moved to.
    m_pool.clear();
    m_preloadPool.clear();
    const QMutexLocker locker(&m_runningMutex);
    m_queued.clear();
}

void ImageLoader::clearCache()
{
    ++m_epoch; // decodes still running must not refill the cache
    m_cache.clear();
    m_bounds.clear();
    // Preloads not started would be thrown away too, and would keep the same files
    // from being preloaded again meanwhile.
    m_preloadPool.clear();
    const QMutexLocker locker(&m_runningMutex);
    m_queued.clear();
}

void ImageLoader::setCacheLimit(int megabytes)
{
    m_cache.setMaxCost(qMax(0, megabytes) * 1024);
}

QString ImageLoader::fileKey(const QString &path, int page)
{
    const QFileInfo info(path);
    return QStringLiteral("%1|%2|%3|%4")
        .arg(path)
        .arg(info.lastModified().toMSecsSinceEpoch())
        .arg(info.size())
        .arg(page);
}

QString ImageLoader::cacheKey(const QString &file, const QSize &bound)
{
    return QStringLiteral("%1|%2x%3").arg(file).arg(bound.width()).arg(bound.height());
}

namespace {
// Whether a decode at `have` is at least as sharp as one at `want` (empty: full size).
bool covers(const QSize &have, const QSize &want)
{
    if (have.isEmpty())
        return true;
    return !want.isEmpty() && have.width() >= want.width() && have.height() >= want.height();
}
} // namespace

const LoadResult *ImageLoader::cached(const QString &file, const QSize &bound) const
{
    const auto bounds = m_bounds.constFind(file);
    if (bounds == m_bounds.constEnd())
        return nullptr;
    for (const QSize &have : *bounds) {
        const LoadResult *result = m_cache.object(cacheKey(file, have));
        // A picture smaller than its bound was decoded whole, which serves any bound.
        if (result && (covers(have, bound) || !result->isReduced()))
            return result;
    }
    return nullptr;
}

void ImageLoader::store(const QString &file, const QSize &bound, const LoadResult &result)
{
    if (!result.error.isEmpty() || result.animated || result.svg)
        return;
    // Forget bounds whose entries the cache has since dropped.
    for (auto it = m_bounds.begin(); it != m_bounds.end();) {
        it->removeIf([&](const QSize &have) { return !m_cache.contains(cacheKey(it.key(), have)); });
        it = it->isEmpty() ? m_bounds.erase(it) : std::next(it);
    }
    // QCache refuses entries larger than its limit, which is what we want.
    const qint64 bytes = result.image.sizeInBytes() + result.display.sizeInBytes();
    if (m_cache.insert(cacheKey(file, bound), new LoadResult(result), int(bytes / 1024) + 1)) {
        QList<QSize> &bounds = m_bounds[file];
        if (!bounds.contains(bound))
            bounds.append(bound);
    }
}

void ImageLoader::started(const QString &file, const Running &running)
{
    const QMutexLocker locker(&m_runningMutex);
    if (m_queued.value(file) == running.bound)
        m_queued.remove(file);
    m_running.insert(file, running);
}

// Returns whether a load() is waiting for this decode.
bool ImageLoader::finished(const QString &file, const QSize &bound)
{
    {
        const QMutexLocker locker(&m_runningMutex);
        for (auto it = m_running.find(file); it != m_running.end() && it.key() == file; ++it) {
            if (it->bound == bound) {
                m_running.erase(it);
                break;
            }
        }
    }
    return m_awaitFile == file && covers(bound, m_awaitBound);
}

bool ImageLoader::isPending(const QString &file, const QSize &bound) const
{
    const QMutexLocker locker(&m_runningMutex);
    if (const auto queued = m_queued.constFind(file); queued != m_queued.cend() && covers(*queued, bound))
        return true;
    for (auto it = m_running.constFind(file); it != m_running.cend() && it.key() == file; ++it) {
        if (covers(it->bound, bound) && it->epoch == m_epoch)
            return true;
    }
    return false;
}

void ImageLoader::deliver(const LoadResult &result, const QString &file, const QSize &bound,
                          quint64 generation)
{
    const bool awaited = finished(file, bound);
    if (generation == m_generation || awaited) {
        m_awaitFile.clear();
        emit loaded(result);
    }
}

void ImageLoader::decodeAhead(const QString &path, const QSize &bound)
{
    if (!QCoreApplication::instance())
        return;
    ahead() = Ahead{path, bound, std::nullopt, nullptr, 0, 0};
    // The application waits for the global pool as it ends.
    QThreadPool::globalInstance()->start([path, bound] {
        LoadResult result = decode(path, bound, 0, false);
        attachDisplay(result);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [path, result] {
            Ahead &state = ahead();
            if (state.path != path)
                return; // dropped: the launch showed something else
            if (ImageLoader *loader = state.waiting) {
                const Ahead taken = std::exchange(state, Ahead());
                loader->tookOverAhead(result, taken.bound, taken.generation, taken.epoch);
            } else {
                state.result = result;
            }
        }, Qt::QueuedConnection);
    });
}

void ImageLoader::tookOverAhead(const LoadResult &result, const QSize &bound, quint64 generation,
                                quint64 epoch)
{
    const QString file = fileKey(result.path, 0);
    if (result.displayVersion != ColorVision::displayVersion()) { // the window set its own since
        if (epoch == m_epoch)
            store(file, bound, result);
        if (generation == m_generation)
            deliverRedisplayed(result, file, bound, generation);
        return;
    }
    if (epoch == m_epoch)
        store(file, bound, result);
    if (generation == m_generation)
        emit loaded(result);
}

void ImageLoader::deliverRedisplayed(LoadResult result, const QString &file, const QSize &bound,
                                     quint64 generation)
{
    Q_UNUSED(bound)
    // Not on the load lane: a cached picture must not wait for a decode under way.
    m_displayPool.start([this, result, file, generation]() mutable {
        attachDisplay(result);
        QMetaObject::invokeMethod(this, [this, result, file, generation] {
            updateCachedDisplay(file, result);
            if (generation == m_generation)
                emit loaded(result);
        }, Qt::QueuedConnection);
    });
}

void ImageLoader::updateCachedDisplay(const QString &file, const LoadResult &result)
{
    const auto bounds = m_bounds.constFind(file);
    if (bounds == m_bounds.constEnd())
        return;
    for (const QSize &have : *bounds) {
        const QString key = cacheKey(file, have);
        const LoadResult *entry = m_cache.object(key);
        if (entry && entry->image.cacheKey() == result.image.cacheKey()) {
            // Inserted again, so that the cache counts the copy's bytes.
            const qint64 bytes = result.image.sizeInBytes() + result.display.sizeInBytes();
            m_cache.insert(key, new LoadResult(result), int(bytes / 1024) + 1);
            return;
        }
    }
}

void ImageLoader::attachDisplay(LoadResult &result)
{
    // The version first: a change made meanwhile leaves this copy out of date, not wrong.
    result.displayVersion = ColorVision::displayVersion();
    result.display = result.svg ? QImage() : ColorVision::forDisplay(result.image, ColorVision::display());
}

void ImageLoader::remakeDisplay(const QImage &image)
{
    const quint64 generation = ++m_displayGeneration;
    m_displayPool.start([this, image, generation] {
        const QImage display = ColorVision::forDisplay(image, ColorVision::display());
        QMetaObject::invokeMethod(this, [this, key = image.cacheKey(), display, generation] {
            if (generation == m_displayGeneration)
                emit displayMade(key, display);
        }, Qt::QueuedConnection);
    });
}

void ImageLoader::load(const QString &path, const QSize &bound, int page)
{
    cancel();
    const quint64 generation = m_generation;
    const quint64 epoch = m_epoch;
    const QString file = fileKey(path, page);

    if (const LoadResult *found = cached(file, bound)) {
        const LoadResult result = *found;
        if (result.displayVersion != ColorVision::displayVersion()) {
            deliverRedisplayed(result, file, bound, generation);
            return;
        }
        QMetaObject::invokeMethod(this, [this, result, generation] {
            if (generation == m_generation)
                emit loaded(result);
        }, Qt::QueuedConnection);
        return;
    }

    // The launch decoded this picture before the window existed, or is decoding it.
    if (Ahead &state = ahead(); !state.path.isEmpty()) {
        // One loader takes it over; another one decodes for itself.
        if (state.path == path && page == 0 && covers(state.bound, bound)
            && (!state.waiting || state.waiting == this)) {
            if (state.result) {
                const Ahead taken = std::exchange(state, Ahead());
                QMetaObject::invokeMethod(this, [this, taken, generation, epoch] {
                    tookOverAhead(*taken.result, taken.bound, generation, epoch);
                }, Qt::QueuedConnection);
            } else {
                state.waiting = this;
                state.generation = generation;
                state.epoch = epoch;
            }
            return;
        }
        if (!state.waiting)
            state = Ahead(); // the launch went elsewhere
    }

    // The worker is decoding this picture already (a preload, usually): wait for it.
    if (isPending(file, bound)) { // cancel() has dropped what was queued
        m_awaitFile = file;
        m_awaitBound = bound;
        return;
    }

    m_pool.start([this, path, bound, page, file, generation, epoch] {
        started(file, {bound, epoch});
        LoadResult result = decode(path, bound, page, false);
        attachDisplay(result);
        QMetaObject::invokeMethod(this, [this, result, file, bound, generation, epoch] {
            if (epoch == m_epoch)
                store(file, bound, result);
            deliver(result, file, bound, generation);
        }, Qt::QueuedConnection);
    });
}

void ImageLoader::preload(const QStringList &paths, const QSize &bound)
{
    const quint64 epoch = m_epoch;
    for (const QString &path : paths) {
        const QString file = fileKey(path, 0);
        if (const LoadResult *found = cached(file, bound)) {
            if (found->displayVersion != ColorVision::displayVersion() && !m_redisplaying.contains(file)) {
                // Only the display copy is out of date: make it again, beside any decode.
                m_redisplaying.insert(file);
                LoadResult result = *found;
                m_displayPool.start([this, result, file]() mutable {
                    attachDisplay(result);
                    QMetaObject::invokeMethod(this, [this, result, file] {
                        m_redisplaying.remove(file);
                        updateCachedDisplay(file, result);
                    }, Qt::QueuedConnection);
                });
            }
            continue;
        }
        if (isPending(file, bound))
            continue;
        {
            const QMutexLocker locker(&m_runningMutex);
            m_queued.insert(file, bound);
        }
        m_preloadPool.start([this, path, bound, file, epoch] {
            started(file, {bound, epoch});
            LoadResult result = decode(path, bound, 0, false);
            attachDisplay(result);
            QMetaObject::invokeMethod(this, [this, result, file, bound, epoch] {
                if (epoch == m_epoch)
                    store(file, bound, result);
                // Preloads carry no generation of their own: only a waiting load() takes them.
                deliver(result, file, bound, quint64(-1));
            }, Qt::QueuedConnection);
        });
    }
}

void ImageLoader::loadMetadata(const LoadResult &result)
{
    const quint64 generation = ++m_metadataGeneration;
    m_metadataPool.clear();
    m_metadataPool.start([this, result, generation] {
        const MetadataRows rows = readMetadata(result);
        QMetaObject::invokeMethod(this, [this, path = result.path, rows, generation] {
            if (generation == m_metadataGeneration)
                emit metadataLoaded(path, rows);
        }, Qt::QueuedConnection);
    });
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
        result.metadata = withMetadata ? readMetadata(result) : MetadataRows();
        return result;
    }
    if (!info.isFile() || !info.isReadable()) {
        result.error = tr("File cannot be read.");
        result.metadata = withMetadata ? readMetadata(result) : MetadataRows();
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
            toDisplayFormat(result);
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
        result.metadata = withMetadata ? readMetadata(result) : MetadataRows();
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
        toDisplayFormat(result);
    }
    if (withMetadata)
        result.metadata = readMetadata(result);
    return result;
}
