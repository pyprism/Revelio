// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "ui/overlay.h"

#include <QHash>

#include <functional>

class QAction;
class QLabel;
class QMenu;
class QToolButton;

// The few controls a mouse needs, floating at the bottom of the image: previous and next,
// zoom, rotate, information and a menu of everything. It shows when the mouse moves and
// fades away after a moment. Every button runs a command that also has a key, so it never
// takes the keyboard focus.
class ControlBar : public Overlay
{
    Q_OBJECT
public:
    using Lookup = std::function<QAction *(const QString &id)>;
    ControlBar(QWidget *area, const Lookup &lookup, std::function<void(double)> zoomTo,
               std::function<QList<QAction *>()> menus);

    void setZoom(double zoom);
    void setPosition(int index, int count); // index from 0; count 0 hides it
    void setAvailable(bool available);      // an image is shown
    void setPinned(bool pinned);            // always shown
    void pulse();                           // the mouse moved: show for a while

    QList<QToolButton *> buttons() const { return m_buttons; }

protected:
    void place() override;
    void themeChanged() override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QToolButton *button(const QString &id, const QString &icon);
    void hideLater();

    Lookup m_lookup;
    QList<QToolButton *> m_buttons;
    QHash<QToolButton *, QString> m_icons;
    QLabel *m_position;
    QToolButton *m_zoom;
    QTimer m_timer;
    bool m_available = false;
    bool m_pinned = false;
    bool m_hovered = false;
    int m_openMenus = 0;
};
