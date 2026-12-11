// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageview.h"

#include "ui/theme.h"

#include "animator.h"
#include "colorvision.h"

#include <QImageReader>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QThreadPool>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <QtMath>

#include <cmath>

namespace {
constexpr double kMinZoom = 0.01;
constexpr double kMaxZoom = 64.0;
constexpr double kZoomStep = 1.25;
constexpr double kPixelGridZoom = 12.0;

QBrush checkerboard()
{
    QImage tile(16, 16, QImage::Format_RGB32);
    tile.fill(QColor(0xcc, 0xcc, 0xcc));
    QPainter painter(&tile);
    painter.fillRect(0, 0, 8, 8, QColor(0x99, 0x99, 0x99));
    painter.fillRect(8, 8, 8, 8, QColor(0x99, 0x99, 0x99));
    painter.end();
    return QBrush(tile);
}
}

ImageView::ImageView(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(200, 150);
    setMouseTracking(true);
    m_indicators.setSingleShot(true);
    m_indicators.setInterval(900);
    connect(&m_indicators, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    setFocusPolicy(Qt::ClickFocus);
    m_hbar = new QScrollBar(Qt::Horizontal, this);
    m_vbar = new QScrollBar(Qt::Vertical, this);
    for (QScrollBar *bar : {m_hbar, m_vbar}) {
        bar->hide();
        bar->setSingleStep(24);
        bar->setFocusPolicy(Qt::NoFocus);
    }
    m_hbar->setAccessibleName(tr("Horizontal scroll bar"));
    m_vbar->setAccessibleName(tr("Vertical scroll bar"));
    // A scroll bar value is the distance of the image's left (top) edge to the
    // widget's left (top) edge, so the pan is half the overflow minus the value.
    connect(m_hbar, &QScrollBar::valueChanged, this, [this](int value) {
        if (m_syncingBars)
            return;
        m_pan.setX(panLimits().extraX - value);
        clampPan();
        update();
        emit zoomChanged();
    });
    connect(m_vbar, &QScrollBar::valueChanged, this, [this](int value) {
        if (m_syncingBars)
            return;
        m_pan.setY(panLimits().extraY - value);
        clampPan();
        update();
        emit zoomChanged();
    });
    clear();
}

void ImageView::setImage(const LoadResult &result)
{
    const bool keep = m_locked && hasImage();
    if (m_fade) {
        m_fade->stop();
        m_fadeFrom = QPixmap();
    }
    if (m_transitions && hasImage() && isVisible() && result.error.isEmpty()) {
        // The image alone: the controls and messages on top of it stay where they are.
        const qreal dpr = devicePixelRatioF();
        m_fadeFrom = QPixmap((QSizeF(size()) * dpr).toSize());
        m_fadeFrom.setDevicePixelRatio(dpr);
        // Opaque where the background is, which blends about three times faster than a
        // snapshot with an alpha channel; render() paints that background over it anyway.
        const QColor background = palette().color(backgroundRole());
        m_fadeFrom.fill(background.alpha() == 255 ? background : QColor(Qt::transparent));
        render(&m_fadeFrom, QPoint(), QRegion(), QWidget::DrawWindowBackground);
        if (!m_fade) {
            m_fade = new QVariantAnimation(this);
            m_fade->setStartValue(1.0);
            m_fade->setEndValue(0.0);
            connect(m_fade, &QVariantAnimation::valueChanged, this, [this] { update(); });
            connect(m_fade, &QVariantAnimation::finished, this, [this] {
                m_fadeFrom = QPixmap();
                update();
            });
        }
        m_fade->setDuration(m_fadeDuration);
        m_fade->start();
    }
    const double zoom = m_zoom;
    const QPointF pan = m_pan;
    const Fit fit = m_fit;

    clear();
    if (!result.error.isEmpty()) {
        clear(result.error);
        return;
    }

    m_message.clear();
    m_path = result.path;
    m_page = result.page;
    m_pageCount = result.pageCount;
    m_image = result.image;
    m_display = result.display.size() == result.image.size() ? result.display : QImage();
    m_svg = result.svg;
    m_fullSize = result.size();
    if (keep) {
        m_zoom = zoom;
        m_pan = pan;
        m_fit = fit;
        clampPan();
    } else {
        panToStartEdge();
    }

    if (result.animated) {
        m_animator = new Animator(result.path, result.format, this);
        if (m_loop != Animator::Loop::Forever)
            m_animator->setLoop(m_loop);
        connect(m_animator, &Animator::frame, this,
                [this, animator = m_animator](const QImage &frame, const QImage &display, int index) {
            if (animator != m_animator)
                return; // queued by an animation that has since been replaced
            m_image = frame;
            m_display = display;
            m_clipMask = QImage();
            m_frameIndex = index;
            update();
            emit frameChanged();
        });
        connect(m_animator, &Animator::info, this,
                [this, animator = m_animator](int frames, qint64 milliseconds) {
            if (animator != m_animator)
                return;
            m_frameCount = frames;
            m_duration = milliseconds;
            emit frameChanged();
        });
        connect(m_animator, &Animator::finished, this, &ImageView::frameChanged);
    }
    viewChanged();
}

void ImageView::replacePixels(const QImage &image, const QImage &display)
{
    if (image.isNull() || m_image.isNull())
        return;
    m_image = image;
    m_display = display.size() == image.size() ? display : QImage();
    m_clipMask = QImage();
    m_requestedFull = false; // the new pixels may still be too few, after a resize
    viewChanged();
    update();
}

void ImageView::setDisplayImage(const QImage &display, qint64 forImage)
{
    if (m_image.isNull() || m_image.cacheKey() != forImage)
        return;
    m_display = display.size() == m_image.size() ? display : QImage();
    update();
}

void ImageView::clear(const QString &message)
{
    delete m_animator;
    m_animator = nullptr;
    m_image = QImage();
    m_display = QImage();
    m_svgShown = QImage();
    m_clipMask = QImage();
    m_selection = QRectF();
    m_selecting = false;
    m_tilt = 0.0;
    m_original = false;
    m_frameIndex = 0;
    m_frameCount = 0;
    m_duration = 0;
    if (m_zoomAnimation)
        m_zoomAnimation->stop();
    m_path.clear();
    m_page = 0;
    m_pageCount = 1;
    m_fullSize = QSize();
    m_svg.reset();
    m_overlay.clear();
    m_message = message.isEmpty() ? tr("No image. Open a file or drop one here.") : message;
    m_isPlaceholder = message.isEmpty();
    m_fit = m_preferredFit;
    m_zoom = 1.0;
    if (m_defaultZoom > 0.0) {
        m_fit = Fit::None;
        m_zoom = m_defaultZoom;
    }
    m_pan = QPointF();
    m_rotation = 0;
    m_flipX = m_flipY = false;
    m_requestedFull = false;
    m_dragging = false;
    unsetCursor();
    viewChanged();
}

void ImageView::clearForLoad()
{
    clear();
    // Not the "no image" placeholder: stepping through a folder would flash it between images.
    m_message.clear();
    m_isPlaceholder = false;
    update();
}

void ImageView::releaseFile()
{
    delete m_animator;
    m_animator = nullptr;
}

QSize ImageView::imageSize() const
{
    return m_svg ? m_svg->defaultSize() : m_fullSize;
}

double ImageView::fitZoom() const
{
    QSizeF size = imageSize();
    if (size.isEmpty())
        return 1.0;
    const double angle = qDegreesToRadians(totalRotation());
    const double c = qAbs(std::cos(angle)), sn = qAbs(std::sin(angle));
    size = QSizeF(size.width() * c + size.height() * sn, size.width() * sn + size.height() * c);
    const double dpr = devicePixelRatioF();
    const double horizontal = width() * dpr / size.width();
    const double vertical = height() * dpr / size.height();
    if (m_fit == Fit::Width)
        return horizontal;
    if (m_fit == Fit::Height)
        return vertical;
    return qMin(qMin(horizontal, vertical), 1.0); // never enlarge small images
}

double ImageView::zoom() const
{
    const double value = m_fit == Fit::None ? m_zoom : fitZoom();
    if (!m_integer)
        return value;
    return value >= 1.0 ? std::floor(value) : 1.0 / std::ceil(1.0 / value - 1e-9);
}

void ImageView::setIntegerZoom(bool integer)
{
    m_integer = integer;
    if (hasImage())
        clampPan();
    viewChanged();
}

QTransform ImageView::imageTransform() const
{
    const QSizeF size = imageSize();
    const double scale = zoom() / devicePixelRatioF();
    QTransform t;
    t.translate(width() / 2.0 + m_pan.x(), height() / 2.0 + m_pan.y());
    t.scale(scale, scale);
    t.rotate(totalRotation());
    if (!m_original)
        t.scale(m_flipX ? -1 : 1, m_flipY ? -1 : 1);
    t.translate(-size.width() / 2.0, -size.height() / 2.0);
    return t;
}

QImage ImageView::renderedImage(const QRect &region) const
{
    if (!hasImage())
        return {};
    QImage source = m_image;
    if (m_svg) {
        // A vector file can declare any size; refuse what could not be held.
        const qint64 bytes = qint64(imageSize().width()) * imageSize().height() * 4;
        const qint64 limit = qint64(QImageReader::allocationLimit()) * 1024 * 1024;
        if (limit > 0 && bytes > limit)
            return {};
        source = QImage(imageSize(), QImage::Format_ARGB32_Premultiplied);
        source.fill(Qt::transparent);
        QPainter painter(&source);
        m_svg->render(&painter);
    }
    if (!region.isEmpty()) {
        // The region is in full-size pixels; the pixels held may be fewer.
        const QSize full = imageSize();
        if (full.isEmpty())
            return {};
        const double sx = double(source.width()) / full.width(), sy = double(source.height()) / full.height();
        const QRect scaled = QRectF(region.x() * sx, region.y() * sy, region.width() * sx, region.height() * sy)
                                 .toAlignedRect()
                                 .intersected(source.rect());
        if (scaled.isEmpty())
            return {};
        source = source.copy(scaled);
    }
    if (!isTransformed())
        return source;
    QTransform t;
    t.rotate(m_rotation + m_tilt);
    t.scale(m_flipX ? -1 : 1, m_flipY ? -1 : 1);
    if (m_tilt != 0.0) // the corners that a turn exposes are transparent
        source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    return source.transformed(t, m_tilt != 0.0 ? Qt::SmoothTransformation : Qt::FastTransformation);
}

void ImageView::setZoom(double zoom, const QPointF &anchor)
{
    if (!hasImage())
        return;
    const double old = this->zoom();
    // In integer mode every step has to reach the next whole factor.
    if (m_integer && zoom > old)
        zoom = old >= 1.0 ? std::floor(old) + 1 : 1.0 / qMax(1.0, std::round(1.0 / old) - 1);
    else if (m_integer && zoom < old)
        zoom = old > 1.0 ? std::round(old) - 1 : 1.0 / (std::round(1.0 / old) + 1);
    // Allow zooming out as far as the fitted size, even for enormous images.
    const double next = qBound(qMin(kMinZoom, fitZoom()), zoom, kMaxZoom);
    if (m_animatedZoom && !m_integer && isVisible() && qAbs(next - old) > 1e-6) {
        if (!m_zoomAnimation) {
            m_zoomAnimation = new QVariantAnimation(this);
            m_zoomAnimation->setDuration(120);
            m_zoomAnimation->setEasingCurve(QEasingCurve::OutCubic);
            connect(m_zoomAnimation, &QVariantAnimation::valueChanged, this,
                    [this](const QVariant &value) { applyZoom(value.toDouble(), m_zoomAnchor); });
        }
        m_zoomAnimation->stop();
        m_zoomAnchor = anchor;
        m_zoomAnimation->setStartValue(old);
        m_zoomAnimation->setEndValue(next);
        m_zoomAnimation->start();
        return;
    }
    if (m_zoomAnimation)
        m_zoomAnimation->stop();
    applyZoom(next, anchor);
}

void ImageView::applyZoom(double next, const QPointF &anchor)
{
    const double old = zoom();
    if (old <= 0.0)
        return;
    // Keep the image point under the anchor fixed.
    m_pan = anchor - center() - (anchor - center() - m_pan) * (next / old);
    m_zoom = next;
    m_fit = Fit::None;
    clampPan();
    viewChanged();
}

void ImageView::setDefaultView(Fit fit, double zoomPercent)
{
    m_preferredFit = fit == Fit::None ? Fit::Window : fit;
    m_defaultZoom = zoomPercent > 0.0 ? qBound(kMinZoom, zoomPercent / 100.0, kMaxZoom) : 0.0;
    if (!hasImage()) {
        m_fit = m_preferredFit;
        if (m_defaultZoom > 0.0) {
            m_fit = Fit::None;
            m_zoom = m_defaultZoom;
        }
    }
}

void ImageView::setFitMode(Fit mode)
{
    if (m_zoomAnimation)
        m_zoomAnimation->stop();
    if (mode != Fit::None) {
        m_preferredFit = mode;
        m_defaultZoom = 0.0;
    }
    m_fit = mode;
    panToStartEdge();
    viewChanged();
}

// Fit to width or height begins at the top or left edge, otherwise centered.
void ImageView::panToStartEdge()
{
    m_pan = QPointF();
    if ((m_fit == Fit::Width || m_fit == Fit::Height) && hasImage()) {
        const QRectF shown = imageTransform().mapRect(QRectF(QPointF(), QSizeF(imageSize())));
        m_pan = QPointF(qMax(0.0, (shown.width() - width()) / 2.0),
                        qMax(0.0, (shown.height() - height()) / 2.0));
    }
}

void ImageView::setZoomPercent(double percent)
{
    setZoom(percent / 100.0, center());
}

ImageView::PanLimits ImageView::panLimits() const
{
    PanLimits limits;
    const QRectF shown = imageTransform().mapRect(QRectF(QPointF(), QSizeF(imageSize())));
    const double thickness = m_scrollBars ? m_hbar->sizeHint().height() : 0;
    // Within a pixel of fitting is fitting: rounding must not bring up a bar.
    limits.horizontal = shown.width() - width() > 1.0;
    limits.vertical = shown.height() - height() > 1.0;
    // A bar covers a strip of the image, so the other direction can overflow only because of it.
    if (thickness > 0) {
        limits.horizontal = limits.horizontal || (limits.vertical && shown.width() - (width() - thickness) > 1.0);
        limits.vertical = limits.vertical || (limits.horizontal && shown.height() - (height() - thickness) > 1.0);
    }
    limits.thickness = int(thickness);
    limits.extraX = (shown.width() - width()) / 2.0;
    limits.extraY = (shown.height() - height()) / 2.0;
    // The far edge only has to reach the edge of what the other bar leaves visible.
    limits.maxX = limits.horizontal ? limits.extraX : 0.0;
    limits.maxY = limits.vertical ? limits.extraY : 0.0;
    limits.minX = limits.horizontal ? -(limits.extraX + (limits.vertical ? thickness : 0)) : 0.0;
    limits.minY = limits.vertical ? -(limits.extraY + (limits.horizontal ? thickness : 0)) : 0.0;
    return limits;
}

void ImageView::clampPan()
{
    const PanLimits limits = panLimits();
    m_pan.setX(qBound(limits.minX, m_pan.x(), limits.maxX));
    m_pan.setY(qBound(limits.minY, m_pan.y(), limits.maxY));
}

void ImageView::pan(const QPointF &delta)
{
    m_pan += delta;
    clampPan();
    updateScrollBars();
    update();
    emit zoomChanged();
}

void ImageView::viewChanged()
{
    // Ask for the full decode once the reduced one would look soft, or when the loupe
    // shows single pixels.
    if (!m_requestedFull && !m_image.isNull() && m_image.width() < m_fullSize.width()
        && (zoom() * m_fullSize.width() > m_image.width() * 1.05 || m_loupe)) {
        m_requestedFull = true;
        emit fullResolutionNeeded();
    }
    updateScrollBars();
    // Without scroll bars, thin marks show for a moment where the view is in the image.
    if (!m_scrollBars && hasImage()) {
        const QRectF shown = imageTransform().mapRect(QRectF(QPointF(), QSizeF(imageSize())));
        if (shown.width() > width() + 1.0 || shown.height() > height() + 1.0)
            m_indicators.start();
    }
    update();
    emit zoomChanged();
}

void ImageView::setBackground(Background background, const QColor &custom)
{
    m_background = background;
    m_customColor = custom;
    update();
}

void ImageView::setOverlay(const QString &text)
{
    m_overlay = text;
    update();
}

void ImageView::syncFrom(const ImageView &other)
{
    m_fit = other.m_fit;
    m_zoom = other.m_zoom;
    m_pan = other.m_pan;
    if (m_fit == Fit::None)
        clampPan();
    update();
}

void ImageView::actualSize()
{
    setZoom(1.0, center());
}

void ImageView::zoomIn()
{
    setZoom(zoom() * kZoomStep, center());
}

void ImageView::zoomOut()
{
    setZoom(zoom() / kZoomStep, center());
}

void ImageView::rotate(int degrees)
{
    m_rotation = (m_rotation + degrees + 360) % 360;
    m_clipMask = QImage();
    m_pan = QPointF();
    viewChanged();
}

void ImageView::rotateClockwise()
{
    rotate(90);
}

void ImageView::rotateCounterClockwise()
{
    rotate(-90);
}

void ImageView::rotateHalf()
{
    rotate(180);
}

// Flips act on what is on screen. Because the flip is applied before the
// rotation in imageTransform(), the rotation direction has to be mirrored too.
void ImageView::flipHorizontal()
{
    m_flipX = !m_flipX;
    m_rotation = (360 - m_rotation) % 360;
    m_tilt = -m_tilt;
    m_pan.setX(-m_pan.x());
    viewChanged();
}

void ImageView::flipVertical()
{
    m_flipY = !m_flipY;
    m_rotation = (360 - m_rotation) % 360;
    m_tilt = -m_tilt;
    m_pan.setY(-m_pan.y());
    viewChanged();
}

void ImageView::resetTransform()
{
    m_rotation = 0;
    m_tilt = 0.0;
    m_flipX = m_flipY = false;
    m_pan = QPointF();
    viewChanged();
}

void ImageView::setTilt(double degrees)
{
    m_tilt = qBound(-45.0, degrees, 45.0);
    m_pan = QPointF();
    viewChanged();
}

void ImageView::setShowOriginal(bool original)
{
    if (m_original == original)
        return;
    m_original = original;
    m_pan = QPointF();
    viewChanged();
}

void ImageView::setPlaceholderHidden(bool hidden)
{
    if (m_placeholderHidden == hidden)
        return;
    m_placeholderHidden = hidden;
    update();
}

void ImageView::setScrollBars(bool visible)
{
    m_scrollBars = visible;
    updateScrollBars();
}

void ImageView::updateScrollBars()
{
    if (!m_scrollBars || !hasImage()) {
        m_hbar->hide();
        m_vbar->hide();
        return;
    }
    const PanLimits limits = panLimits();
    const int thickness = limits.thickness;
    const int horizontal = limits.horizontal ? int(std::ceil(limits.maxX - limits.minX)) : 0;
    const int vertical = limits.vertical ? int(std::ceil(limits.maxY - limits.minY)) : 0;
    // The room the image has once the other bar is taken off.
    const int usableWidth = width() - (limits.vertical ? thickness : 0);
    const int usableHeight = height() - (limits.horizontal ? thickness : 0);
    m_syncingBars = true;
    m_hbar->setRange(0, horizontal);
    m_hbar->setPageStep(usableWidth);
    m_hbar->setValue(int(std::lround(limits.extraX - m_pan.x())));
    m_vbar->setRange(0, vertical);
    m_vbar->setPageStep(usableHeight);
    m_vbar->setValue(int(std::lround(limits.extraY - m_pan.y())));
    m_syncingBars = false;
    m_hbar->setGeometry(0, height() - thickness, usableWidth, thickness);
    m_vbar->setGeometry(width() - thickness, 0, thickness, usableHeight);
    m_hbar->setVisible(limits.horizontal);
    m_vbar->setVisible(limits.vertical);
}

void ImageView::setBorder(int width, const QColor &color)
{
    m_borderWidth = qMax(0, width);
    m_borderColor = color;
    update();
}

void ImageView::setGuides(Guides guides)
{
    m_guides = guides;
    update();
}

void ImageView::setLoupe(bool loupe)
{
    m_loupe = loupe;
    if (loupe)
        viewChanged(); // the file's own pixels, not the reduced ones
    update();
}

void ImageView::setClipping(bool clipping)
{
    m_clipping = clipping;
    m_clipMask = QImage();
    update();
}

namespace {
// Marks pixels that are (nearly) black in blue and (nearly) white in red.
QImage buildClipMask(QImage source)
{
    constexpr int kLimit = 3000;
    if (qMax(source.width(), source.height()) > kLimit)
        source = source.scaled(kLimit, kLimit, Qt::KeepAspectRatio, Qt::FastTransformation);
    source = source.convertToFormat(QImage::Format_ARGB32);
    QImage mask(source.size(), QImage::Format_ARGB32);
    for (int y = 0; y < source.height(); ++y) {
        const QRgb *in = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        QRgb *out = reinterpret_cast<QRgb *>(mask.scanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            const int r = qRed(in[x]), g = qGreen(in[x]), b = qBlue(in[x]);
            if (qAlpha(in[x]) == 0)
                out[x] = 0;
            else if (r >= 253 || g >= 253 || b >= 253)
                out[x] = qRgba(255, 0, 0, 170);
            else if (r <= 2 && g <= 2 && b <= 2)
                out[x] = qRgba(0, 90, 255, 170);
            else
                out[x] = 0;
        }
    }
    return mask;
}
} // namespace

// The mask of the picture on show. It is made on a thread of its own and drawn once it is
// there, so that painting never waits for it.
QImage ImageView::clipMask()
{
    if (!m_clipMask.isNull() || m_image.isNull() || m_clipPending)
        return m_clipMask;
    m_clipPending = true;
    const QImage source = m_image;
    const qint64 key = source.cacheKey();
    QPointer<ImageView> self(this);
    QThreadPool::globalInstance()->start([self, source, key] {
        const QImage mask = buildClipMask(source);
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, mask, key] {
            if (!self)
                return;
            self->m_clipPending = false;
            if (!self->m_image.isNull() && self->m_image.cacheKey() == key)
                self->m_clipMask = mask;
            self->update(); // draws the mask, or asks for the one of the picture now on show
        }, Qt::QueuedConnection);
    });
    return m_clipMask;
}

void ImageView::setSelection(const QRectF &region)
{
    const QRectF bounded = region.normalized().intersected(QRectF(QPointF(), QSizeF(m_fullSize)));
    const QRectF next = bounded.width() < 1 || bounded.height() < 1 ? QRectF() : bounded;
    if (next == m_selection)
        return;
    m_selection = next;
    update();
    emit selectionChanged();
}

void ImageView::togglePause()
{
    if (m_animator)
        m_animator->setPaused(!m_animator->isPaused());
}

void ImageView::nextFrame()
{
    if (!m_animator)
        return;
    if (!m_animator->isPaused())
        m_animator->setPaused(true);
    m_animator->step();
}

void ImageView::previousFrame()
{
    if (m_animator)
        m_animator->stepBack();
}

void ImageView::firstFrame()
{
    if (m_animator)
        m_animator->first();
}

void ImageView::lastFrame()
{
    if (m_animator)
        m_animator->last();
}

void ImageView::setLoopMode(Animator::Loop loop)
{
    m_loop = loop;
    if (m_animator)
        m_animator->setLoop(loop);
}

void ImageView::setPlaybackSpeed(double speed)
{
    if (m_animator)
        m_animator->setSpeed(speed);
}

void ImageView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (m_background == Background::Theme) {
        // A shade deeper than the window, so that the image area reads as a canvas.
        painter.fillRect(rect(), Theme::tokens(palette()).canvas);
    } else if (m_background == Background::Light)
        painter.fillRect(rect(), QColor(0xf2, 0xf2, 0xf2));
    else if (m_background == Background::Dark)
        painter.fillRect(rect(), QColor(0x1b, 0x1b, 0x1b));
    else if (m_background == Background::Custom && m_customColor.isValid())
        painter.fillRect(rect(), m_customColor);

    if (!hasImage()) {
        if (!(m_placeholderHidden && m_isPlaceholder))
            painter.drawText(rect().adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap,
                             m_message);
        return;
    }

    const QRectF full{QPointF(), QSizeF(imageSize())};
    const QTransform transform = imageTransform();
    if (m_background == Background::Checkerboard && (m_svg || m_image.hasAlphaChannel())) {
        if (transform.type() <= QTransform::TxScale) {
            painter.fillRect(transform.mapRect(full), checkerboard());
        } else { // tilted: only the image, not the corners of the box around it
            QPainterPath outline;
            outline.addPolygon(transform.map(QPolygonF(full)));
            painter.fillPath(outline, checkerboard());
        }
    }

    painter.save();
    // Keep hard pixel edges when magnifying.
    const bool reduced = !m_svg && m_image.width() < m_fullSize.width();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, zoom() < 1.0 || reduced);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(transform, true);
    if (m_svg && ColorVision::display().isNone()) {
        m_svg->render(&painter, full);
    } else if (m_svg) {
        // Drawn as on screen, then shown through the color vision transform. Made again
        // only when the view or the transform changes, not on every paint.
        painter.resetTransform();
        const QRect area = transform.mapRect(full).toAlignedRect().intersected(rect());
        const quint64 version = ColorVision::displayVersion();
        if (m_svgShown.isNull() || m_svgArea != area || m_svgTransform != transform || m_svgVersion != version) {
            const qreal dpr = devicePixelRatioF();
            QImage drawn((QSizeF(area.size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
            drawn.setDevicePixelRatio(dpr);
            drawn.fill(Qt::transparent);
            if (!drawn.isNull()) {
                QPainter inner(&drawn);
                inner.setRenderHint(QPainter::Antialiasing);
                inner.translate(-area.topLeft());
                inner.setTransform(transform, true);
                m_svg->render(&inner, full);
            }
            const QImage shown = ColorVision::forDisplay(drawn, ColorVision::display());
            m_svgShown = shown.isNull() ? drawn : shown;
            m_svgArea = area;
            m_svgTransform = transform;
            m_svgVersion = version;
        }
        painter.drawImage(area.topLeft(), m_svgShown);
    } else if (!m_image.isNull())
        painter.drawImage(full, m_display.isNull() ? m_image : m_display);
    painter.restore();

    // Pixel grid at high zoom, drawn only over the visible area.
    if (!m_svg && zoom() >= kPixelGridZoom) {
        const QRect visible = transform.inverted().mapRect(QRectF(rect())).toAlignedRect()
                                  .intersected(full.toRect());
        painter.setPen(QPen(QColor(128, 128, 128, 120), 0));
        for (int x = visible.left(); x <= visible.right() + 1; ++x)
            painter.drawLine(transform.map(QLineF(x, visible.top(), x, visible.bottom() + 1)));
        for (int y = visible.top(); y <= visible.bottom() + 1; ++y)
            painter.drawLine(transform.map(QLineF(visible.left(), y, visible.right() + 1, y)));
    }

    if (m_clipping && !m_svg && !m_image.isNull()) {
        painter.save();
        painter.setTransform(transform, true);
        painter.drawImage(full, clipMask());
        painter.restore();
    }

    if (m_borderWidth > 0) {
        painter.setRenderHint(QPainter::Antialiasing);
        QColor color = m_borderColor;
        if (!color.isValid())
            color = palette().color(QPalette::Mid);
        painter.setPen(QPen(color, m_borderWidth));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolygon(transform.map(QPolygonF(full)));
    }

    if (m_guides != Guides::None) {
        const int cells = m_guides == Guides::Thirds ? 3 : 10;
        const QColor light(255, 255, 255, 190), dark(0, 0, 0, 120);
        for (const QColor &color : {dark, light}) {
            painter.setPen(QPen(color, 0));
            for (int i = 1; i < cells; ++i) {
                const double x = full.width() * i / cells, y = full.height() * i / cells;
                painter.drawLine(transform.map(QLineF(x, 0, x, full.height())));
                painter.drawLine(transform.map(QLineF(0, y, full.width(), y)));
            }
            painter.translate(1, 1); // second pass gives the line an edge on dark images
        }
        painter.resetTransform();
    }

    if (!m_selection.isEmpty()) {
        const QPolygonF region = transform.map(QPolygonF(m_selection));
        painter.setBrush(QColor(255, 255, 255, 30));
        painter.setPen(QPen(Qt::black, 1));
        painter.drawPolygon(region);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(Qt::white, 1, Qt::DashLine));
        painter.drawPolygon(region);
    }

    if (m_loupe && m_hovering && !m_svg && !m_image.isNull()) {
        const QPointF point = transform.inverted().map(m_hover);
        if (QRectF(QPointF(), QSizeF(m_fullSize)).contains(point)) {
            constexpr int kSide = 25, kMagnify = 8;
            const double scaleX = double(m_image.width()) / m_fullSize.width();
            const double scaleY = double(m_image.height()) / m_fullSize.height();
            const QPoint source(int(point.x() * scaleX), int(point.y() * scaleY));
            const QRect area(source - QPoint(kSide / 2, kSide / 2), QSize(kSide, kSide));
            QImage patch(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
            patch.fill(Qt::black);
            QPainter inner(&patch);
            inner.drawImage(QPoint(), m_display.isNull() ? m_image : m_display, area); // as on screen
            inner.end();
            const int size = kSide * kMagnify;
            QPoint at = (m_hover + QPointF(24, 24)).toPoint();
            if (at.x() + size > width())
                at.setX(int(m_hover.x()) - size - 24);
            if (at.y() + size > height())
                at.setY(int(m_hover.y()) - size - 24);
            // In a small window neither side has room: stay inside it.
            at.setX(qBound(0, at.x(), qMax(0, width() - size)));
            at.setY(qBound(0, at.y(), qMax(0, height() - size)));
            const QRect box(at, QSize(size, size));
            painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            // Turned and mirrored as the picture under it is, so it shows what is around the pointer.
            painter.save();
            painter.setClipRect(box);
            painter.translate(box.x() + size / 2.0, box.y() + size / 2.0);
            painter.rotate(totalRotation());
            if (!m_original)
                painter.scale(m_flipX ? -1 : 1, m_flipY ? -1 : 1);
            painter.drawImage(QRect(-size / 2, -size / 2, size, size), patch);
            painter.restore();
            painter.setPen(QPen(Qt::black, 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(box);
            const QRect centre(box.x() + (kSide / 2) * kMagnify, box.y() + (kSide / 2) * kMagnify,
                               kMagnify, kMagnify);
            painter.setPen(QPen(Qt::white, 1));
            painter.drawRect(centre);
        }
    }

    if (m_fade && m_fade->state() == QAbstractAnimation::Running && !m_fadeFrom.isNull()) {
        painter.setOpacity(m_fade->currentValue().toDouble());
        painter.drawPixmap(0, 0, m_fadeFrom);
        painter.setOpacity(1.0);
    }

    if (m_indicators.isActive()) {
        const QRectF shown = imageTransform().mapRect(QRectF(QPointF(), QSizeF(imageSize())));
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(128, 128, 128, 170));
        constexpr double kThickness = 4.0, kMargin = 5.0;
        if (shown.width() > width() + 1.0) {
            const double track = width() - 4 * kMargin;
            const double length = qMax(24.0, track * width() / shown.width());
            const double at = qBound(0.0, -shown.left() / (shown.width() - width()), 1.0) * (track - length);
            painter.drawRoundedRect(QRectF(2 * kMargin + at, height() - kMargin - kThickness, length, kThickness),
                                    kThickness / 2, kThickness / 2);
        }
        if (shown.height() > height() + 1.0) {
            const double track = height() - 4 * kMargin;
            const double length = qMax(24.0, track * height() / shown.height());
            const double at = qBound(0.0, -shown.top() / (shown.height() - height()), 1.0) * (track - length);
            painter.drawRoundedRect(QRectF(width() - kMargin - kThickness, 2 * kMargin + at, kThickness, length),
                                    kThickness / 2, kThickness / 2);
        }
    }

    if (!m_overlay.isEmpty()) {
        const QRect box = painter.fontMetrics().boundingRect(m_overlay).adjusted(-8, -4, 8, 4);
        const QRect placed(QPoint(12, height() - box.height() - 12), box.size());
        painter.fillRect(placed, QColor(0, 0, 0, 160));
        painter.setPen(Qt::white);
        painter.drawText(placed, Qt::AlignCenter, m_overlay);
    }
}

void ImageView::resizeEvent(QResizeEvent *)
{
    if (hasImage())
        clampPan();
    viewChanged();
}

// Trackpad gestures: pinch to zoom, two-finger double tap to toggle 100%.
bool ImageView::event(QEvent *event)
{
    if (event->type() == QEvent::NativeGesture && hasImage()) {
        auto *gesture = static_cast<QNativeGestureEvent *>(event);
        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            // The value is the change since the previous event. Integer zoom
            // would turn every tiny change into a whole step, so skip it there.
            if (!m_integer)
                setZoom(zoom() * (1.0 + gesture->value()), gesture->position());
            return true;
        }
        if (gesture->gestureType() == Qt::SmartZoomNativeGesture) {
            if (m_fit == Fit::None)
                setFitMode(m_preferredFit);
            else
                setZoom(1.0, gesture->position());
            return true;
        }
    }
    return QWidget::event(event);
}

void ImageView::wheelEvent(QWheelEvent *event)
{
    // Scrolling zooms. With the preference set, devices that report scroll phases
    // (trackpads, and on macOS the Magic Mouse) pan instead, and Ctrl (Cmd) zooms.
    // Pixel deltas do not identify them: macOS reports those for wheels too.
    const bool trackpad = m_scrollPans && event->phase() != Qt::NoScrollPhase;
    if (trackpad && !(event->modifiers() & Qt::ControlModifier)) {
        const QPointF delta = event->pixelDelta().isNull() ? QPointF(event->angleDelta()) / 4.0
                                                           : QPointF(event->pixelDelta());
        if (hasImage() && !delta.isNull())
            pan(delta);
    } else {
        const double steps = event->angleDelta().y() / 120.0;
        if (steps != 0.0)
            setZoom(zoom() * std::pow(kZoomStep, steps), event->position());
    }
    event->accept();
}

void ImageView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !hasImage()) {
        event->ignore();
        return;
    }
    if (event->modifiers() & Qt::ShiftModifier) {
        // Shift + drag chooses a region, for example for the histogram.
        m_selecting = true;
        m_selectionStart = imageTransform().inverted().map(event->position());
        setSelection(QRectF());
        setCursor(Qt::CrossCursor);
        return;
    }
    if (!m_selection.isEmpty())
        clearSelection(); // a plain click drops the region
    m_dragging = true;
    m_dragPosition = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void ImageView::mouseMoveEvent(QMouseEvent *event)
{
    m_hover = event->position();
    m_hovering = true;
    if (m_loupe)
        update();
    if (m_selecting) {
        const QPointF now = imageTransform().inverted().map(event->position());
        setSelection(QRectF(m_selectionStart, now));
        return;
    }
    if (m_dragging) {
        pan(event->position() - m_dragPosition);
        m_dragPosition = event->position();
        return;
    }
    if (!hasImage() || m_image.isNull())
        return;
    const QPointF point = imageTransform().inverted().map(event->position());
    const QPoint pixel(int(std::floor(point.x())), int(std::floor(point.y())));
    if (!QRect(QPoint(), m_fullSize).contains(pixel)) {
        emit pixelHovered(pixel, QColor());
        return;
    }
    // The buffer may be smaller than the file's image.
    const int x = qMin(m_image.width() - 1, int(qint64(pixel.x()) * m_image.width() / m_fullSize.width()));
    const int y = qMin(m_image.height() - 1, int(qint64(pixel.y()) * m_image.height() / m_fullSize.height()));
    emit pixelHovered(pixel, m_image.pixelColor(x, y));
}

void ImageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = false;
        m_selecting = false;
        unsetCursor();
    }
}

void ImageView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && !m_selection.isEmpty()) {
        clearSelection();
        return;
    }
    QWidget::keyPressEvent(event);
}

void ImageView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        emit doubleClicked();
}

void ImageView::leaveEvent(QEvent *)
{
    m_hovering = false;
    if (m_loupe)
        update();
    emit pixelHovered(QPoint(), QColor());
}
