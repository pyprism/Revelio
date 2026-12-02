// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "tools.h"

#include <QDialog>

class QAction;
class QSettings;

// Edits preferences and keyboard shortcuts and stores them in QSettings.
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    SettingsDialog(const QList<QAction *> &actions, QWidget *parent = nullptr);
    // The first pair of actions sharing a key, or an empty string.
    static QString conflict(const QList<QPair<QString, QList<QKeySequence>>> &shortcuts);
};

// Lets the user review duplicate groups. Nothing is ever selected or removed
// without the user doing it.
class DuplicatesDialog : public QDialog
{
    Q_OBJECT
public:
    DuplicatesDialog(const Duplicates::Groups &groups, QWidget *parent = nullptr);

signals:
    void openRequested(const QString &path);
};

// Two images side by side with synchronized zoom and pan.
class CompareDialog : public QDialog
{
    Q_OBJECT
public:
    CompareDialog(const QString &left, const QString &right, QWidget *parent = nullptr);
};
