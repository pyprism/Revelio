// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "ui/overlay.h"

#include <functional>

class QLineEdit;
class QListWidget;

// The keyboard's way to everything: type part of a command's name (the letters in order
// are enough), see its key, press Enter. Also opens recent items and goes to an image by
// its number.
class CommandPalette : public Overlay
{
    Q_OBJECT
public:
    struct Entry
    {
        QString id;     // remembered for "recent"
        QString text;   // what is searched and shown
        QString detail; // shown quietly after it: a folder, a menu
        QString keys;   // shown on the right
        std::function<void()> run;
    };
    explicit CommandPalette(QWidget *area);

    // `goTo` handles a typed number (0: no images to go to).
    void open(const QList<Entry> &entries, const QStringList &recentIds, int imageCount,
              std::function<void(int)> goTo);
    void close();

    QLineEdit *field() const { return m_field; }
    QListWidget *list() const { return m_list; }

    // How well `query` matches `text`: -1 for not at all, higher is better. The query's
    // letters must appear in order; starts of words and runs of letters count most.
    static int score(const QString &query, const QString &text);

signals:
    void ran(const QString &id);

protected:
    void place() override;
    void themeChanged() override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void fill();
    void run(int row);

    QLineEdit *m_field;
    QListWidget *m_list;
    class QAction *m_searchIcon = nullptr;
    QList<Entry> m_entries;
    QStringList m_recent;
    int m_imageCount = 0;
    std::function<void(int)> m_goTo;
};
