// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imagepipeline.h"

#include "colorvision.h"
#include "imageview.h"
#include "playlist.h"

ImagePipeline::ImagePipeline(ImageView *view, const Playlist *playlist,
                             std::function<QString()> shownPath, QObject *parent)
    : QObject(parent)
    , m_view(view)
    , m_playlist(playlist)
    , m_shownPath(std::move(shownPath))
{
    connect(&m_loader, &ImageLoader::loaded, this, &ImagePipeline::received);
    connect(&m_loader, &ImageLoader::metadataLoaded, this, &ImagePipeline::metadataLoaded);
    connect(&m_loader, &ImageLoader::displayMade, m_view,
            [view = m_view](qint64 key, const QImage &display) { view->setDisplayImage(display, key); });
    m_sharpenTimer.setSingleShot(true);
    m_sharpenTimer.setInterval(150);
    connect(&m_sharpenTimer, &QTimer::timeout, this, &ImagePipeline::loadSharper);
    connect(m_view, &ImageView::fullResolutionNeeded, this, [this] {
        if (sharperBound().isEmpty())
            loadSharper(); // zooming in: the full image, at once
        else
            m_sharpenTimer.start();
    });
    connect(m_view, &ImageView::zoomChanged, this, [this] {
        if (m_sharpenTimer.isActive())
            m_sharpenTimer.start(); // still resizing: wait until it stops
    });
}

void ImagePipeline::show(const QString &path)
{
    m_loadingFull = false;
    m_showing = true;
    m_sharpenTimer.stop();
    m_loader.load(path, decodeBound());
}

void ImagePipeline::showPage(int page)
{
    m_loadingFull = false;
    m_showing = true;
    m_sharpenTimer.stop();
    m_loader.load(m_shownPath(), decodeBound(), page);
}

void ImagePipeline::refreshDisplay()
{
    if (!m_view->image().isNull())
        m_loader.remakeDisplay(m_view->image());
    m_view->update(); // a vector picture is drawn through the transform as it paints
    preloadNeighbors();
}

void ImagePipeline::cancel()
{
    m_loader.cancel();
    m_showing = false;
    m_sharpenTimer.stop();
    if (m_loadingFull) { // the view asked once; let it ask again
        m_loadingFull = false;
        m_view->rearmFullResolution();
    }
}

QSize ImagePipeline::decodeBound() const
{
    // A larger window decodes the shown image again (loadSharper); a smaller one is
    // served by the decodes made for the larger one.
    return boundFor((QSizeF(m_view->size()) * m_view->devicePixelRatioF()).toSize());
}

QSize ImagePipeline::boundFor(const QSize &devicePixels)
{
    constexpr int kStep = 128;
    const QSize floor(1280, 800); // small windows share one bound
    const auto side = [](int value, int least) {
        return value <= least ? least : (value + kStep - 1) / kStep * kStep;
    };
    return QSize(side(devicePixels.width(), floor.width()), side(devicePixels.height(), floor.height()));
}

// The bound that would show the image sharply as it is zoomed now, or an empty size if
// only the full image will do.
QSize ImagePipeline::sharperBound() const
{
    if (m_view->loupe())
        return {}; // the loupe shows the file's own pixels
    const QSize bound = decodeBound();
    const QSize full = m_view->imageSize();
    if (full.isEmpty())
        return {};
    const double scale = qMin(1.0, qMin(double(bound.width()) / full.width(),
                                        double(bound.height()) / full.height()));
    const bool enough = m_view->zoom() <= scale * 1.001;
    const bool sharper = scale * full.width() > m_view->image().width() * 1.05;
    return enough && sharper ? bound : QSize();
}

void ImagePipeline::loadSharper()
{
    m_sharpenTimer.stop();
    const QString path = m_shownPath();
    const QImage &shown = m_view->image();
    if (path.isEmpty() || m_view->path() != path || shown.isNull())
        return; // another image
    // Another page, or the file again, is on its way: what is shown now is not to stay.
    // Neither is a picture sharp enough after all, unless the loupe needs its pixels.
    if (m_showing
        || (!m_view->loupe() && m_view->zoom() * m_view->imageSize().width() <= shown.width() * 1.05)) {
        m_view->rearmFullResolution();
        return;
    }
    m_loadingFull = true;
    m_loader.load(path, sharperBound(), m_view->page());
}

void ImagePipeline::received(const LoadResult &result)
{
    if (result.path != m_shownPath())
        return;
    if (m_loadingFull) {
        m_loadingFull = false;
        if (!result.error.isEmpty() || result.image.isNull()) {
            m_view->rearmFullResolution(); // keep what is shown
            return;
        }
        m_view->replacePixels(result.image, result.display);
        keepDisplayCurrent(result);
        emit sharpened();
        preloadNeighbors(); // the load dropped the queued preloads
        return;
    }
    m_showing = false;
    emit shown(result);
    keepDisplayCurrent(result);
}

// A picture whose display copy was made before the transform last changed (D or G while
// it was decoding) gets a new one.
void ImagePipeline::keepDisplayCurrent(const LoadResult &result)
{
    if (!result.image.isNull() && result.displayVersion != ColorVision::displayVersion()
        && m_view->image().cacheKey() == result.image.cacheKey())
        m_loader.remakeDisplay(result.image);
}

void ImagePipeline::preloadNeighbors()
{
    if (!m_preload)
        return;
    // In the order they are decoded: the next one, the one after it in the direction of
    // travel when the cache holds that many pictures this size, and the one behind.
    const QSize bound = decodeBound();
    // A display copy for color vision doubles what each picture costs.
    const qint64 bytes = qint64(bound.width()) * bound.height() * 4 * (ColorVision::display().isNone() ? 1 : 2);
    const bool twoAhead = bytes * 5 <= m_loader.cacheLimit();
    const QString shown = m_shownPath();
    QStringList neighbors;
    for (const int delta : {m_travel, twoAhead ? 2 * m_travel : 0, -m_travel}) {
        const QString path = delta != 0 ? m_playlist->peek(delta) : QString();
        if (!path.isEmpty() && path != shown && !neighbors.contains(path))
            neighbors << path;
    }
    m_loader.preload(neighbors, bound);
}
