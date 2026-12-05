// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "ui/overlay.h"

class QLineEdit;
class QMenu;
class QTreeWidget;

// Every key, grouped as the menus are, read from the commands themselves: a key changed
// in the preferences shows as changed. Type to narrow it down; Esc closes.
class ShortcutSheet : public Overlay
{
    Q_OBJECT
public:
    explicit ShortcutSheet(QWidget *area);

    void open(const QList<QMenu *> &menus);
    void close();
    QTreeWidget *tree() const { return m_tree; }
    QLineEdit *field() const { return m_field; }

protected:
    void place() override;
    void themeChanged() override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void filter(const QString &text);

    QLineEdit *m_field;
    QTreeWidget *m_tree;
};
