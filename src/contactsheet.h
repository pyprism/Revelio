// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QDialog>
#include <QImage>
#include <QList>
#include <QStringList>

// One image made of many, arranged in a grid. Every picture is scaled to fit a
// square cell; an optional caption goes under it.
QImage buildContactSheet(const QList<QImage> &images, const QStringList &captions = {},
                         int columns = 0, int cell = 200);

// Shows a finished picture and offers to save it.
class PreviewDialog : public QDialog
{
    Q_OBJECT
public:
    PreviewDialog(const QString &title, const QImage &image, QWidget *parent = nullptr);
};
