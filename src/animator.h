// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QImage>
#include <QObject>
#include <QThread>

// Plays an animated image. Frames are decoded on a private thread, one at a
// time, so only the frame on screen and the next one exist in memory.
class Animator : public QObject
{
    Q_OBJECT
public:
    Animator(const QString &path, const QByteArray &format, QObject *parent = nullptr);
    ~Animator() override;

    bool isPaused() const { return m_paused; }
    void setPaused(bool paused);
    void step();                 // show the next frame while paused
    void setSpeed(double speed); // 1.0 = as stored in the file

signals:
    void frame(const QImage &image, int index);

private:
    QThread m_thread;
    QObject *m_worker;
    bool m_paused = false;
};
