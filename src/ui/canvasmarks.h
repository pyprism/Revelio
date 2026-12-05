// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QTimer>
#include <QWidget>

class QVariantAnimation;

// A thin line along the top of the image area while an image takes long to load.
// Quick loads never show it.
class BusyLine : public QWidget
{
    Q_OBJECT
public:
    explicit BusyLine(QWidget *area);
    void start();
    void stop();
    bool isRunning() const { return m_delay.isActive() || isVisible(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QTimer m_delay;
    QVariantAnimation *m_sweep;
};

// Where dragged files will land: an outlined area over the image while they hover.
class DropZone : public QWidget
{
    Q_OBJECT
public:
    explicit DropZone(QWidget *area);

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
};
