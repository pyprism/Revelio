// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageview.h"

#include "animator.h"

#include <QImageReader>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QSvgRenderer>
#include <QWheelEvent>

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
    clear();
}

void ImageView::setImage(const LoadResult &result)
{
    const bool keep = m_locked && hasImage();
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
        connect(m_animator, &Animator::frame, this,
                [this, animator = m_animator](const QImage &frame, int) {
            if (animator != m_animator)
                return; // queued by an animation that has since been replaced
            m_image = frame;
            update();
        });
    }
    viewChanged();
}

void ImageView::replacePixels(const QImage &image)
{
    if (image.isNull() || m_image.isNull())
        return;
    m_image = image;
    update();
}

void ImageView::clear(const QString &message)
{
    delete m_animator;
    m_animator = nullptr;
    m_image = QImage();
    m_path.clear();
    m_page = 0;
    m_pageCount = 1;
    m_fullSize = QSize();
    m_svg.reset();
    m_overlay.clear();
    m_message = message.isEmpty() ? tr("No image. Open a file or drop one here.") : message;
    m_fit = m_preferredFit;
    m_zoom = 1.0;
    m_pan = QPointF();
    m_rotation = 0;
    m_flipX = m_flipY = false;
    m_requestedFull = false;
    m_dragging = false;
    unsetCursor();
    viewChanged();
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
    if (m_rotation % 180 != 0)
        size.transpose();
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
    t.rotate(m_rotation);
    t.scale(m_flipX ? -1 : 1, m_flipY ? -1 : 1);
    t.translate(-size.width() / 2.0, -size.height() / 2.0);
    return t;
}

QImage ImageView::renderedImage() const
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
    if (!isTransformed())
        return source;
    QTransform t;
    t.rotate(m_rotation);
    t.scale(m_flipX ? -1 : 1, m_flipY ? -1 : 1);
    return source.transformed(t);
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
    // Keep the image point under the anchor fixed.
    m_pan = anchor - center() - (anchor - center() - m_pan) * (next / old);
    m_zoom = next;
    m_fit = Fit::None;
    clampPan();
    viewChanged();
}

void ImageView::setFitMode(Fit mode)
{
    if (mode != Fit::None)
        m_preferredFit = mode;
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

void ImageView::clampPan()
{
    const QRectF shown = imageTransform().mapRect(QRectF(QPointF(), QSizeF(imageSize())));
    const double maxX = qMax(0.0, (shown.width() - width()) / 2.0);
    const double maxY = qMax(0.0, (shown.height() - height()) / 2.0);
    m_pan.setX(qBound(-maxX, m_pan.x(), maxX));
    m_pan.setY(qBound(-maxY, m_pan.y(), maxY));
}

void ImageView::pan(const QPointF &delta)
{
    m_pan += delta;
    clampPan();
    update();
    emit zoomChanged();
}

void ImageView::viewChanged()
{
    // Ask for the full decode once the reduced one would look soft.
    if (!m_requestedFull && !m_image.isNull() && m_image.width() < m_fullSize.width()
        && zoom() * m_fullSize.width() > m_image.width() * 1.05) {
        m_requestedFull = true;
        emit fullResolutionNeeded();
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
    m_pan.setX(-m_pan.x());
    viewChanged();
}

void ImageView::flipVertical()
{
    m_flipY = !m_flipY;
    m_rotation = (360 - m_rotation) % 360;
    m_pan.setY(-m_pan.y());
    viewChanged();
}

void ImageView::resetTransform()
{
    m_rotation = 0;
    m_flipX = m_flipY = false;
    m_pan = QPointF();
    viewChanged();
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

void ImageView::setPlaybackSpeed(double speed)
{
    if (m_animator)
        m_animator->setSpeed(speed);
}

void ImageView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (m_background == Background::Light)
        painter.fillRect(rect(), QColor(0xf2, 0xf2, 0xf2));
    else if (m_background == Background::Dark)
        painter.fillRect(rect(), QColor(0x1b, 0x1b, 0x1b));
    else if (m_background == Background::Custom && m_customColor.isValid())
        painter.fillRect(rect(), m_customColor);

    if (!hasImage()) {
        painter.drawText(rect().adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap,
                         m_message);
        return;
    }

    const QRectF full{QPointF(), QSizeF(imageSize())};
    const QTransform transform = imageTransform();
    if (m_background == Background::Checkerboard && (m_svg || m_image.hasAlphaChannel()))
        painter.fillRect(transform.mapRect(full), checkerboard());

    painter.save();
    // Keep hard pixel edges when magnifying.
    const bool reduced = !m_svg && m_image.width() < m_fullSize.width();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, zoom() < 1.0 || reduced);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(transform, true);
    if (m_svg)
        m_svg->render(&painter, full);
    else if (!m_image.isNull())
        painter.drawImage(full, m_image);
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
    m_dragging = true;
    m_dragPosition = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void ImageView::mouseMoveEvent(QMouseEvent *event)
{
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
    const int x = qMin(m_image.width() - 1, pixel.x() * m_image.width() / m_fullSize.width());
    const int y = qMin(m_image.height() - 1, pixel.y() * m_image.height() / m_fullSize.height());
    emit pixelHovered(pixel, m_image.pixelColor(x, y));
}

void ImageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = false;
        unsetCursor();
    }
}

void ImageView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        emit doubleClicked();
}

void ImageView::leaveEvent(QEvent *)
{
    emit pixelHovered(QPoint(), QColor());
}
