// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QImage>
#include <QObject>
#include <QThread>

#include <atomic>
#include <memory>

// Plays an animated image. Frames are decoded on a private thread, one at a
// time, so only the frame on screen and the next one exist in memory.
class Animator : public QObject
{
    Q_OBJECT
public:
    Animator(const QString &path, const QByteArray &format, QObject *parent = nullptr);
    ~Animator() override;

    enum class Loop { Forever, Once, StopAtEnd };

    bool isPaused() const { return m_paused; }
    void setPaused(bool paused);
    void step();                 // show the next frame while paused
    void setSpeed(double speed); // 1.0 = as stored in the file
    // Forever repeats; Once plays through and ends on the first frame; StopAtEnd
    // ends on the last frame.
    void setLoop(Loop loop);
    // Shows one frame and pauses. Out of range indexes are clamped.
    void jumpTo(int index);
    void stepBack();
    void first() { jumpTo(0); }
    void last() { jumpTo(-1); }

signals:
    void frame(const QImage &image, int index);
    // Frame count and total length, once known (read in the background).
    void info(int frames, qint64 milliseconds);
    // Playback reached the end and stopped.
    void finished();

private:
    QThread m_thread;
    std::unique_ptr<QThread> m_counter;
    std::atomic_bool m_stopCounting{false};
    QObject *m_worker;
    bool m_paused = false;
};
