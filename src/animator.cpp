// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "animator.h"

#include "colorvision.h"
#include "imageloader.h"

#include <QColorSpace>
#include <QImageReader>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>

#include <memory>

namespace {

// As the first picture is shown: in sRGB, when the file carries a profile of its own.
void toSrgb(QImage &image)
{
    static const QColorSpace srgb(QColorSpace::SRgb);
    if (ImageLoader::colorManagement() && image.colorSpace().isValid() && image.colorSpace() != srgb)
        image.convertToColorSpace(srgb);
}

// Lives on the animator thread.
class FrameWorker : public QObject
{
public:
    FrameWorker(Animator *owner, const QString &path, const QByteArray &format)
        : m_owner(owner), m_path(path), m_format(format), m_timer(this)
    {
        m_timer.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, [this] { advance(); });
    }

    void setPaused(bool paused)
    {
        m_paused = paused;
        if (paused) {
            m_timer.stop();
            // A pass may now never end by itself: count the length while idle.
            if (!m_reported)
                QMetaObject::invokeMethod(this, [this] { countLength(); }, Qt::QueuedConnection);
        } else {
            advance();
        }
    }

    void setSpeed(double speed) { m_speed = qBound(0.1, speed, 10.0); }
    void setLoop(Animator::Loop loop) { m_loop = loop; }

    void back()
    {
        const int shown = m_index - 1; // m_index is the next frame to read
        const int count = m_reader ? m_reader->imageCount() : 0;
        jump(shown > 0 ? shown - 1 : (count > 0 ? count - 1 : 0));
    }

    // Shows frame `target` (-1 = the last one) and stops playing.
    void jump(int target)
    {
        m_timer.stop();
        m_paused = true;
        m_inFlight = false;
        m_tallying = false; // the delays are added up again on the next pass from the start
        if (!m_reader)
            rewind();
        const int count = m_reader->imageCount();
        if (count > 0)
            target = target < 0 ? count - 1 : qMin(target, count - 1);
        else if (target < 0)
            target = 0;
        QImage image;
        if (!m_reader->jumpToImage(target) || !m_reader->read(&image)) {
            // A format that cannot seek: read from the start.
            rewind();
            for (int i = 0; i <= target; ++i) {
                if (!m_reader->read(&image))
                    break;
            }
        }
        if (image.isNull())
            return;
        toSrgb(image);
        m_index = m_reader->currentImageNumber() + 1;
        Animator *owner = m_owner;
        const int shown = qMax(0, m_reader->currentImageNumber());
        const QImage display = ColorVision::forDisplay(image, ColorVision::display());
        QMetaObject::invokeMethod(owner, [owner, image, display, shown] { emit owner->frame(image, display, shown); },
                                  Qt::QueuedConnection);
        // Stepping by hand leaves no pass from the start to add the delays up in: count
        // them now, once, after this frame is shown.
        if (!m_reported)
            QMetaObject::invokeMethod(this, [this] { countLength(); }, Qt::QueuedConnection);
    }

    // The next frame is only scheduled once the screen thread took this one, so
    // a slow interface cannot let frames pile up in memory.
    void taken(int delay)
    {
        m_inFlight = false;
        if (!m_paused)
            m_timer.start(delay);
    }

    void advance()
    {
        if (m_inFlight)
            return;
        QImage image;
        bool fromStart = false; // this frame begins a pass through the whole animation
        if (!m_reader) {
            rewind();
            fromStart = true;
        }
        if (!m_reader->canRead() || !m_reader->read(&image)) {
            // The animation has ended.
            reportTally();
            if (m_loop != Animator::Loop::Forever) {
                const bool toFirst = m_loop == Animator::Loop::Once;
                Animator *owner = m_owner;
                m_paused = true;
                m_timer.stop();
                if (toFirst)
                    jump(0);
                QMetaObject::invokeMethod(owner, [owner] { emit owner->finished(); },
                                          Qt::QueuedConnection);
                return;
            }
            rewind();
            fromStart = true;
            if (!m_reader->read(&image))
                return; // damaged file: keep the last good frame
        }
        toSrgb(image);
        const int stored = m_reader->nextImageDelay();
        const int delay = int((stored > 10 ? stored : 100) / m_speed);
        const int index = qMax(0, m_reader->currentImageNumber());
        if (fromStart && !m_reported) { // a pass from the start: add up its delays
            m_tallying = true;
            m_frames = 0;
            m_total = 0;
        }
        if (m_tallying) {
            ++m_frames;
            m_total += stored > 10 ? stored : 100;
        }
        m_index = index + 1;
        m_inFlight = true;
        Animator *owner = m_owner;
        const QImage display = ColorVision::forDisplay(image, ColorVision::display()); // on this thread
        QMetaObject::invokeMethod(owner, [this, owner, image, display, index, delay] {
            emit owner->frame(image, display, index);
            // The owner's destructor joins this thread, so the worker is alive here.
            QMetaObject::invokeMethod(this, [this, delay] { taken(delay); }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    }

private:
    void rewind()
    {
        m_reader = std::make_unique<QImageReader>(m_path, m_format);
        m_index = 0;
        // The count comes from the file's structure, without decoding; the length
        // once a pass has played.
        if (!m_counted) {
            m_counted = true;
            m_count = m_reader->imageCount();
            if (m_count > 0)
                emitInfo(m_count, 0);
        }
    }

    // Reads every frame once to add up the delays; only when playback has not, and may
    // not (paused, or stepped through by hand).
    void countLength()
    {
        if (m_reported)
            return;
        QImageReader reader(m_path, m_format);
        int frames = 0;
        qint64 total = 0;
        QImage image;
        while (reader.canRead() && reader.read(&image)) {
            const int stored = reader.nextImageDelay();
            total += stored > 10 ? stored : 100;
            ++frames;
        }
        if (frames == 0)
            return;
        m_tallying = false;
        m_reported = true;
        emitInfo(m_count > 0 ? m_count : frames, total);
    }

    void reportTally()
    {
        if (!m_tallying || m_reported || m_frames == 0)
            return;
        m_tallying = false;
        m_reported = true;
        emitInfo(m_count > 0 ? m_count : m_frames, m_total);
    }

    void emitInfo(int frames, qint64 milliseconds)
    {
        Animator *owner = m_owner;
        QMetaObject::invokeMethod(owner, [owner, frames, milliseconds] { emit owner->info(frames, milliseconds); },
                                  Qt::QueuedConnection);
    }

    Animator *m_owner;
    QString m_path;
    QByteArray m_format;
    std::unique_ptr<QImageReader> m_reader;
    QTimer m_timer;
    int m_index = 0;
    double m_speed = 1.0;
    Animator::Loop m_loop = Animator::Loop::Forever;
    bool m_paused = false;
    bool m_inFlight = false;
    bool m_counted = false;  // the frame count was looked up
    bool m_tallying = false; // adding up the delays of a pass from the first frame
    bool m_reported = false; // the length is known
    int m_count = 0;  // from the file's structure; 0 if unknown
    int m_frames = 0; // played in the pass being added up
    qint64 m_total = 0;
};

FrameWorker *frameWorker(QObject *object)
{
    return static_cast<FrameWorker *>(object);
}

} // namespace

Animator::Animator(const QString &path, const QByteArray &format, QObject *parent)
    : QObject(parent)
    , m_worker(new FrameWorker(this, path, format))
{
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    // Playback that ran to its end has stopped: the screen side must say so too.
    connect(this, &Animator::finished, this, [this] { m_paused = true; });
    m_thread.start();
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { frameWorker(w)->advance(); });

}

Animator::~Animator()
{
    m_thread.quit();
    m_thread.wait(); // at most the frame being decoded
}

void Animator::setPaused(bool paused)
{
    m_paused = paused;
    QMetaObject::invokeMethod(m_worker, [w = m_worker, paused] { frameWorker(w)->setPaused(paused); });
}

void Animator::step()
{
    if (m_paused)
        QMetaObject::invokeMethod(m_worker, [w = m_worker] { frameWorker(w)->advance(); });
}

void Animator::setLoop(Loop loop)
{
    QMetaObject::invokeMethod(m_worker, [w = m_worker, loop] { frameWorker(w)->setLoop(loop); });
}

void Animator::jumpTo(int index)
{
    m_paused = true;
    QMetaObject::invokeMethod(m_worker, [w = m_worker, index] { frameWorker(w)->jump(index); });
}

void Animator::stepBack()
{
    // The worker knows which frame is showing; ask it for the one before.
    m_paused = true;
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { frameWorker(w)->back(); });
}

void Animator::setSpeed(double speed)
{
    QMetaObject::invokeMethod(m_worker, [w = m_worker, speed] { frameWorker(w)->setSpeed(speed); });
}
