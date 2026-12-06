// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "imageloader.h"

#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>

#include <functional>

class ImageView;
class Playlist;

// Gets pictures onto the view: the size to decode at, the sharper decode when the view
// grows or zooms in, and the preloading of neighbors. The window decides what to show
// and what to do with each picture; this decides how it is decoded.
class ImagePipeline : public QObject
{
    Q_OBJECT
public:
    // `shownPath` is the window's file on screen, which a rename can change in place.
    ImagePipeline(ImageView *view, const Playlist *playlist, std::function<QString()> shownPath,
                  QObject *parent = nullptr);

    // Decodes `path` at the size of the view; shown() follows.
    void show(const QString &path);
    // Another page of the shown file.
    void showPage(int page);
    // Drops all requests; the picture on screen stays.
    void cancel();
    void preloadNeighbors();
    // Decodes these at the view's size ahead of a show() that is about to come.
    void preload(const QStringList &paths) { m_loader.preload(paths, decodeBound()); }

    void setPreload(bool preload) { m_preload = preload; }
    // The direction of the last step, +1 or -1: preloading leans that way.
    void setTravel(int direction) { m_travel = direction; }
    void setCacheLimit(int megabytes) { m_loader.setCacheLimit(megabytes); }
    void clearCache() { m_loader.clearCache(); }
    void loadMetadata(const LoadResult &result) { m_loader.loadMetadata(result); }
    // The display transform changed: the picture on screen and the neighbors' cached
    // copies are made again, without decoding.
    void refreshDisplay();

    // The view in device pixels, rounded up so that a small resize keeps the same bound.
    QSize decodeBound() const;
    // The bound for an area of this many device pixels, rounded the same way.
    static QSize boundFor(const QSize &devicePixels);

signals:
    // A decode of the file on screen at the view's size: a new picture or page.
    void shown(const LoadResult &result);
    // The picture on screen was replaced by a sharper decode of itself.
    void sharpened();
    void metadataLoaded(const QString &path, const MetadataRows &rows);

private:
    QSize sharperBound() const;
    void loadSharper();
    void received(const LoadResult &result);
    void keepDisplayCurrent(const LoadResult &result);

    ImageView *m_view;
    const Playlist *m_playlist;
    std::function<QString()> m_shownPath;
    ImageLoader m_loader;
    QTimer m_sharpenTimer;      // a resize comes in many steps: decode once it settles
    bool m_loadingFull = false; // a sharper decode of the shown image, at a larger bound or full size
    bool m_showing = false;     // a show() or showPage() not yet delivered: nothing to sharpen
    bool m_preload = true;
    int m_travel = 1;
};
