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
    // `display` is the frame as shown, for color vision; null when the same.
    void frame(const QImage &image, const QImage &display, int index);
    // Frame count and total length (0 until a pass has played), once known.
    void info(int frames, qint64 milliseconds);
    // Playback reached the end and stopped.
    void finished();

private:
    QThread m_thread;
    QObject *m_worker;
    bool m_paused = false;
};
