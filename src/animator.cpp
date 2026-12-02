// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "animator.h"

#include <QImageReader>
#include <QTimer>

#include <memory>

namespace {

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
        if (paused)
            m_timer.stop();
        else
            advance();
    }

    void setSpeed(double speed) { m_speed = qBound(0.1, speed, 10.0); }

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
        if (!m_reader || !m_reader->canRead())
            rewind();
        if (!m_reader->read(&image)) {
            rewind();
            if (!m_reader->read(&image))
                return; // damaged file: keep the last good frame
        }
        const int stored = m_reader->nextImageDelay();
        const int delay = int((stored > 10 ? stored : 100) / m_speed);
        const int index = m_index++;
        m_inFlight = true;
        Animator *owner = m_owner;
        QMetaObject::invokeMethod(owner, [this, owner, image, index, delay] {
            emit owner->frame(image, index);
            // The owner's destructor joins this thread, so the worker is alive here.
            QMetaObject::invokeMethod(this, [this, delay] { taken(delay); }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    }

private:
    void rewind()
    {
        m_reader = std::make_unique<QImageReader>(m_path, m_format);
        m_index = 0;
    }

    Animator *m_owner;
    QString m_path;
    QByteArray m_format;
    std::unique_ptr<QImageReader> m_reader;
    QTimer m_timer;
    int m_index = 0;
    double m_speed = 1.0;
    bool m_paused = false;
    bool m_inFlight = false;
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
    m_thread.start();
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { frameWorker(w)->advance(); });
}

Animator::~Animator()
{
    m_thread.quit();
    m_thread.wait();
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

void Animator::setSpeed(double speed)
{
    QMetaObject::invokeMethod(m_worker, [w = m_worker, speed] { frameWorker(w)->setSpeed(speed); });
}
