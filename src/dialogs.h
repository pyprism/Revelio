// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "tools.h"

#include <QDialog>
#include <QList>
#include <QSet>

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
    void trashRequested(const QStringList &paths);
};

// Two images side by side with synchronized zoom and pan.
class CompareDialog : public QDialog
{
    Q_OBJECT
public:
    CompareDialog(const QString &left, const QString &right, QWidget *parent = nullptr);
};

// Two images on top of each other: blended, as a pixel difference, or one at a
// time (Space switches), at one zoom and position.
class OverlayDialog : public QDialog
{
    Q_OBJECT
public:
    OverlayDialog(const QImage &first, const QString &firstName, const QImage &second,
                  const QString &secondName, QWidget *parent = nullptr);

    // `second` is scaled to fit `first` and centered; the result has the size of `first`.
    static QImage blend(const QImage &first, const QImage &second, double opacity);
    // Absolute difference per channel, multiplied by `gain` (brighter = more different).
    static QImage difference(const QImage &first, const QImage &second, int gain);
    // Average difference between two images, 0 (identical) to 100 (opposite).
    static double meanDifference(const QImage &first, const QImage &second);

private:
    void refresh();
    QImage m_first, m_second;
    QImage m_fitted; // the second, fitted to the first
    double m_mean = 0.0; // mean difference in percent
    class ImageView *m_view;
    class QComboBox *m_mode;
    class QSlider *m_opacity;
    class QSpinBox *m_gain;
    class QLabel *m_info;
    QString m_names[2];
};

// Lists the image formats this build can read and lets the user switch some off.
class FormatsDialog : public QDialog
{
    Q_OBJECT
public:
    FormatsDialog(const QList<QByteArray> &formats, const QSet<QByteArray> &disabled,
                  const QString &diagnostics, QWidget *parent = nullptr);
    QSet<QByteArray> disabled() const;

private:
    class QListWidget *m_list;
};
