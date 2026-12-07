// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "colorvision.h"

#include <QDialog>
#include <QImage>

class QLabel;
class QSlider;
class QStackedWidget;
class QToolButton;

// Finds the color correction that works best for one person on this display: they pick
// the panel in which hidden shapes stand out most, then the weakest correction that
// still shows them, then check it on a picture. Tuning, not a medical test.
class ColorVisionDialog : public QDialog
{
    Q_OBJECT
public:
    // `sample` is shown corrected at the last step (the picture on screen, or nothing);
    // `toggleKey` is what turns correction on and off.
    explicit ColorVisionDialog(const QImage &sample, const QString &toggleKey = QStringLiteral("D"),
                               QWidget *parent = nullptr);

    ColorVision::Type type() const { return m_type; }
    double amount() const { return m_amount; }

private:
    QWidget *introPage();
    QWidget *typePage();
    QWidget *strengthPage();
    QWidget *directPage();
    QWidget *resultPage();
    void chooseType(ColorVision::Type type);
    void chooseAmount(double amount);
    void showResult();
    void updatePreview();

    QStackedWidget *m_pages = nullptr;
    QList<QToolButton *> m_strengthTiles;
    QLabel *m_summary = nullptr;
    QLabel *m_before = nullptr;
    QLabel *m_after = nullptr;
    QWidget *m_previews = nullptr;
    QSlider *m_slider = nullptr;
    QWidget *m_strengthRow = nullptr;
    QImage m_sample;
    QString m_toggleKey;
    ColorVision::Type m_type = ColorVision::Type::None;
    double m_amount = 0.0;
};
