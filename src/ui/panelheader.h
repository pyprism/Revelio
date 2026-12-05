// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QWidget>

class QDockWidget;
class QLabel;
class QToolButton;

// The thin header every panel shares: its name, buttons of its own, and Close. It
// replaces the dock's title bar, so a panel can still be dragged by it.
class PanelHeader : public QWidget
{
    Q_OBJECT
public:
    explicit PanelHeader(QDockWidget *dock);

    // A button of the panel's own, before Close. `icon` names an interface icon.
    QToolButton *addButton(const QString &name, const QString &icon, const QString &tip);
    void setButtonIcon(QToolButton *button, const QString &icon);

protected:
    void changeEvent(QEvent *event) override;

private:
    void refresh();

    QDockWidget *m_dock;
    QLabel *m_title;
    QToolButton *m_close;
    class QHBoxLayout *m_row;
};
