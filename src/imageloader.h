// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QCache>
#include <QHash>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QSize>
#include <QString>
#include <QThreadPool>

#include <memory>

class QSvgRenderer;

using MetadataRows = QList<QPair<QString, QString>>;

struct LoadResult
{
    QString path;
    QImage image;                      // raster formats, possibly reduced in size
    QSize fullSize;                    // size of the file's image after orientation
    std::shared_ptr<QSvgRenderer> svg; // vector formats
    QByteArray format;                 // detected from content
    bool animated = false;
    int page = 0;
    int pageCount = 1;                 // multi-page files such as TIFF
    MetadataRows metadata;
    QString error;                     // empty on success
    QString profileName;               // embedded ICC profile, empty if none
    bool profileApplied = false;       // converted to sRGB for display

    QSize size() const;
    bool isReduced() const;
};

Q_DECLARE_METATYPE(LoadResult)

// Decodes images on a single worker thread and keeps recent ones in a
// byte-limited cache. Only the newest load() request is delivered. A decode at a
// larger bound stands in for a smaller one, and a request for a picture that is
// being decoded waits for that decode instead of starting another.
class ImageLoader : public QObject
{
    Q_OBJECT
public:
    explicit ImageLoader(QObject *parent = nullptr);
    ~ImageLoader() override;

    // An empty bound decodes at full resolution.
    void load(const QString &path, const QSize &bound = QSize(), int page = 0,
              bool withMetadata = true);
    void preload(const QStringList &paths, const QSize &bound);
    void cancel();
    void clearCache();
    void setCacheLimit(int megabytes);
    int cachedCount() const { return m_cache.size(); }

    // When off, embedded color profiles are not applied (for checking an image
    // as it was stored). On by default. Clear the cache after changing it.
    static void setColorManagement(bool enabled);
    static bool colorManagement();

    // Metadata means reading the file again; re-decodes of the same file skip it.
    static LoadResult decode(const QString &path, const QSize &bound = QSize(), int page = 0,
                             bool withMetadata = true);

    // For tests: called on the decoding thread as each decode() starts and as it ends.
    // Set it before any decoding begins and clear it after all has finished.
    using DecodeObserver = void (*)(const QString &path, const QSize &bound, bool finished);
    static void setDecodeObserver(DecodeObserver observer);

signals:
    void loaded(const LoadResult &result);

private:
    // Identifies the file as it is now and the page; the bound is kept apart.
    static QString fileKey(const QString &path, int page);
    static QString cacheKey(const QString &file, const QSize &bound);
    const LoadResult *cached(const QString &file, const QSize &bound) const;
    void store(const QString &file, const QSize &bound, const LoadResult &result);
    // Records a decode as running on the worker, until its result reaches this thread.
    struct Running
    {
        QSize bound;
        bool withMetadata = false;
        quint64 epoch = 0;
    };
    void started(const QString &file, const Running &running);
    bool finished(const QString &file, const QSize &bound);
    // Running, or queued as a preload.
    bool isPending(const QString &file, const QSize &bound, bool withMetadata) const;
    void deliver(const LoadResult &result, const QString &file, const QSize &bound, quint64 generation);

    QThreadPool m_pool;
    QCache<QString, LoadResult> m_cache; // cost in KiB; GUI thread only
    QHash<QString, QList<QSize>> m_bounds; // file key -> bounds that may be in m_cache
    mutable QMutex m_runningMutex;
    QMultiHash<QString, Running> m_running; // file key -> decodes started and not delivered
    QHash<QString, QSize> m_queued; // file key -> bound of a preload not started yet
    // A load() that waits for a decode already running.
    QString m_awaitFile;
    QSize m_awaitBound;
    quint64 m_generation = 0;
    quint64 m_epoch = 0; // bumped when the cache is cleared
};
