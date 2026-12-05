// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QColor>
#include <QFont>
#include <QPalette>

class QApplication;

// The few values the whole interface is drawn with, for the light and the dark theme:
// surfaces, text levels, the accent, lines, corners and spacing. Everything that has a
// color of its own takes it from here, so the parts look like one application.
namespace Theme {

struct Tokens
{
    bool dark = false;
    QColor canvas;        // behind the image: a step deeper than the window
    QColor surface;       // window, panels, info line
    QColor raised;        // floating things: controls, messages, the palette
    QColor line;          // dividers, hairlines
    QColor text;          // primary
    QColor textSecondary; // labels, units, keys
    QColor textFaint;     // hints, placeholders
    QColor accent;
    QColor accentSoft;    // selected rows: the accent, quietly
    QColor hover;         // rows and buttons under the pointer
};

constexpr int kRadius = 6;       // rows, buttons, fields
constexpr int kRadiusLarge = 10; // floating panels
constexpr int kSpace = 8;        // the unit of spacing; 4, 8, 12, 16 are used

Tokens tokens(const QPalette &palette);

// "rgba(r, g, b, a)" for style sheets.
QString css(const QColor &color);

// Digits of one width, so changing numbers (zoom, position, pixel values) do not jitter.
QFont tabular(QFont font);

// Puts the theme into effect, and again whenever the system's colors change.
void install(QApplication *app);

} // namespace Theme
