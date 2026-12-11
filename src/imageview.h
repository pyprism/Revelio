// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "animator.h"
#include "imageloader.h"

#include <QColor>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QTimer>
#include <QTransform>
#include <QWidget>

class QScrollBar;
class QVariantAnimation;

// Displays one image. Zoom, rotation and flips only affect painting;
// the decoded pixels and the file are never modified.
class ImageView : public QWidget
{
    Q_OBJECT
public:
    enum class Fit { None, Window, Width, Height };
    enum class Background { Theme, Light, Dark, Checkerboard, Custom };
    enum class Guides { None, Thirds, Grid };

    explicit ImageView(QWidget *parent = nullptr);

    void setImage(const LoadResult &result);
    // Swaps in a sharper decode of the same image without moving the view.
    void replacePixels(const QImage &image, const QImage &display = QImage());
    // What is painted in place of image(), for color vision (null: image() itself).
    const QImage &displayImage() const { return m_display; }
    // A display copy made for the image with this cache key; ignored if another is shown.
    void setDisplayImage(const QImage &display, qint64 forImage);
    void clear(const QString &message = QString()); // releases all image data
    void clearForLoad(); // releases all image data and shows nothing while the next one loads

    bool hasImage() const { return !m_image.isNull() || m_svg; }
    const QImage &image() const { return m_image; }
    QString path() const { return m_path; } // file the pixels came from
    int page() const { return m_page; }
    int pageCount() const { return m_pageCount; }
    void releaseFile(); // stops animation so the file is no longer open
    // Visible pixels with rotation and flips applied; only `region` of the picture (in
    // its own full-size pixels, before turning) if one is given.
    QImage renderedImage(const QRect &region = {}) const;
    QSize imageSize() const;
    double zoom() const; // 1.0 = one image pixel per screen pixel
    Fit fitMode() const { return m_fit; }
    Fit preferredFit() const { return m_preferredFit; }
    // What a newly shown image starts with: a fit mode, or a fixed zoom if given (percent).
    void setDefaultView(Fit fit, double zoomPercent = 0.0);
    bool isAnimated() const { return m_animator != nullptr; }
    int rotation() const { return m_rotation; }
    bool isTransformed() const { return m_rotation != 0 || m_flipX || m_flipY || m_tilt != 0.0; }
    // Extra rotation in degrees on top of the quarter turns, -45..45.
    double tilt() const { return m_tilt; }
    void setTilt(double degrees);
    // Shows the image without rotation or flips, to compare with the edited view.
    bool showsOriginal() const { return m_original; }
    void setShowOriginal(bool original);
    void setScrollBars(bool visible);
    void setBorder(int width, const QColor &color = QColor());
    void setAnimatedZoom(bool animated) { m_animatedZoom = animated; }
    void setGuides(Guides guides);
    Guides guides() const { return m_guides; }
    void setLoupe(bool loupe);
    bool loupe() const { return m_loupe; }
    void setClipping(bool clipping);
    bool clipping() const { return m_clipping; }
    // Fades from the previous image to the next one, in `milliseconds`.
    void setTransitions(bool transitions, int milliseconds = 250)
    {
        m_transitions = transitions;
        m_fadeDuration = milliseconds;
    }
    bool transitions() const { return m_transitions; }
    // Region chosen with Shift + drag, in image pixels; empty when there is none.
    QRect selection() const { return m_selection.toAlignedRect(); }
    void setSelection(const QRectF &region);
    void clearSelection() { setSelection(QRectF()); }
    // Animation: which frame is on screen and how long the whole animation is.
    int frameIndex() const { return m_frameIndex; }
    int frameCount() const { return m_frameCount; }
    qint64 animationDuration() const { return m_duration; }
    bool isAnimationPaused() const { return m_animator && m_animator->isPaused(); }
    QString message() const { return m_message; }
    // "No image" with no reason given (nothing was opened), rather than an error.
    bool showsPlaceholder() const { return !hasImage() && m_isPlaceholder; }
    // Something else covers the empty view (the start screen): its text is not painted.
    void setPlaceholderHidden(bool hidden);
    QTransform imageTransform() const; // image coordinates to widget coordinates

    void setFitMode(Fit mode);
    void setZoomPercent(double percent);
    // Zooms only by whole factors (or whole fractions) so pixels stay even.
    void setIntegerZoom(bool integer);
    // When set, trackpad scrolling moves the image instead of zooming.
    void setScrollPans(bool pans) { m_scrollPans = pans; }
    void panBy(const QPointF &delta) { pan(delta); }
    // The sharper decode asked for was not made: ask again when the view next changes.
    void rearmFullResolution() { m_requestedFull = false; }
    void setBackground(Background background, const QColor &custom = QColor());
    void setOverlay(const QString &text);
    // Copies zoom and position, for side-by-side comparison. Emits nothing.
    void syncFrom(const ImageView &other);
    // Keeps zoom and position when the next image is shown.
    void setViewLocked(bool locked) { m_locked = locked; }

public slots:
    void fitToWindow() { setFitMode(Fit::Window); }
    void fitToWidth() { setFitMode(Fit::Width); }
    void fitToHeight() { setFitMode(Fit::Height); }
    void actualSize();
    void zoomIn();
    void zoomOut();
    void rotateClockwise();
    void rotateCounterClockwise();
    void rotateHalf();
    void flipHorizontal();
    void flipVertical();
    void resetTransform();
    void togglePause();
    void nextFrame();
    void previousFrame();
    void firstFrame();
    void lastFrame();
    void setLoopMode(Animator::Loop loop);
    void setPlaybackSpeed(double speed);

signals:
    void zoomChanged();
    void fullResolutionNeeded();
    void pixelHovered(const QPoint &position, const QColor &color); // invalid when outside
    void doubleClicked();
    void frameChanged();
    void selectionChanged();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    double fitZoom() const;
    void setZoom(double zoom, const QPointF &anchor);
    void rotate(int degrees);
    void pan(const QPointF &delta);
    struct PanLimits {
        bool horizontal = false, vertical = false; // overflow, counting the strip a bar covers
        int thickness = 0;
        double extraX = 0, extraY = 0; // half the overflow of the full widget
        double minX = 0, maxX = 0, minY = 0, maxY = 0;
    };
    PanLimits panLimits() const;
    void clampPan();
    void panToStartEdge();
    void viewChanged();
    void applyZoom(double zoom, const QPointF &anchor);
    void updateScrollBars();
    double totalRotation() const { return m_original ? 0.0 : m_rotation + m_tilt; }
    QImage clipMask();
    QPointF center() const { return {width() / 2.0, height() / 2.0}; }

    QImage m_image;
    QImage m_display; // m_image as shown, for color vision; null: m_image
    // A vector picture drawn for the screen and shown through the color vision
    // transform: the area, the view and the transform it was made for.
    QImage m_svgShown;
    QRect m_svgArea;
    QTransform m_svgTransform;
    quint64 m_svgVersion = 0;
    QString m_path;
    int m_page = 0;
    int m_pageCount = 1;
    QSize m_fullSize;
    std::shared_ptr<QSvgRenderer> m_svg;
    Animator *m_animator = nullptr;
    QString m_message;
    bool m_isPlaceholder = true;
    bool m_placeholderHidden = false;
    QTimer m_indicators; // while running, where the view is in a large image shows
    QString m_overlay;

    Fit m_fit = Fit::Window;
    Fit m_preferredFit = Fit::Window;
    double m_defaultZoom = 0.0;
    double m_zoom = 1.0;
    QPointF m_pan; // offset of the image center from the widget center
    int m_rotation = 0;
    double m_tilt = 0.0;
    bool m_original = false;
    bool m_flipX = false;
    bool m_flipY = false;
    QScrollBar *m_hbar = nullptr;
    QScrollBar *m_vbar = nullptr;
    bool m_scrollBars = false;
    bool m_syncingBars = false;
    int m_borderWidth = 0;
    QColor m_borderColor;
    bool m_animatedZoom = false;
    QVariantAnimation *m_zoomAnimation = nullptr;
    QPointF m_zoomAnchor;
    Guides m_guides = Guides::None;
    bool m_loupe = false;
    QPointF m_hover;
    bool m_hovering = false;
    bool m_clipping = false;
    QImage m_clipMask;
    bool m_clipPending = false; // a mask is being made
    bool m_transitions = false;
    QPixmap m_fadeFrom;
    QVariantAnimation *m_fade = nullptr;
    int m_fadeDuration = 250;
    QRectF m_selection;
    bool m_selecting = false;
    QPointF m_selectionStart;
    Animator::Loop m_loop = Animator::Loop::Forever;
    int m_frameIndex = 0;
    int m_frameCount = 0;
    qint64 m_duration = 0;
    bool m_locked = false;
    bool m_integer = false;
    bool m_scrollPans = false;
    bool m_requestedFull = false;
    QPointF m_dragPosition;
    bool m_dragging = false;
    Background m_background = Background::Theme;
    QColor m_customColor;
};
