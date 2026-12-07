// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QWidget>

#include <functional>

class QAction;
class QListWidget;
class QPushButton;

// What an empty window shows: open an image, a folder or the clipboard, the recent items,
// and where to find the keys. All of it works from the keyboard: Tab moves, Enter opens.
class StartScreen : public QWidget
{
    Q_OBJECT
public:
    using Lookup = std::function<QAction *(const QString &id)>;
    StartScreen(QWidget *area, const Lookup &lookup, std::function<void(const QString &)> openPath);

    void refresh(); // the recent items and the keys shown
    QListWidget *recentList() const { return m_recent; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    quint64 m_generation = 0; // the latest check of the recent files
    Lookup m_lookup;
    std::function<void(const QString &)> m_openPath;
    QList<QPushButton *> m_buttons;
    QListWidget *m_recent;
    class QLabel *m_recentTitle;
    class QLabel *m_hint;
};
