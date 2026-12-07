// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QColor>
#include <QImage>
#include <QSize>
#include <QString>

#include <array>

// Help for people with color vision deficiency: a correction that moves colors they
// confuse apart, names for colors, and a highlight of one family of hues. All of it is
// for display: files, copies and the pixel readout keep the original colors.
namespace ColorVision {

// Which cones are weak or missing: L (protan), M (deutan) or S (tritan).
enum class Type { None = 0, Protan, Deutan, Tritan };

// A 3x3 matrix over linear sRGB, row by row.
struct Matrix
{
    std::array<float, 9> m{1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool isIdentity() const;
};

// How a viewer with this deficiency sees linear sRGB (Machado, Oliveira and Fernandes
// 2009); severity from 0 (none) to 1 (dichromacy).
Matrix simulation(Type type, double severity);

// The correction for a viewer of this type, `amount` from 0 (none) to 1 (full): what
// the viewer cannot see of a color is moved into what they can (daltonization).
Matrix correction(Type type, double amount);

// The direction in linear sRGB along which colors look the same to a dichromat.
std::array<float, 3> confusionAxis(Type type);

QColor transformed(const QColor &color, const Matrix &matrix);

// Families of hues, as people name them. None for grays, whites and blacks.
// Light purples are called magenta, but are one family with purple here.
enum class Hue { None = -1, Red, Orange, Yellow, YellowGreen, Green, Cyan, Blue, Purple };
constexpr int kHueCount = 8;
Hue hueOf(const QColor &color);
QString hueName(Hue hue);

// "dark grayish green", "light blue", "brown", "white".
QString colorName(const QColor &color);

// What is shown in place of an image's own colors.
struct Display
{
    Matrix correction;   // identity: none
    Hue highlight = Hue::None; // only this family keeps its colors; the rest turns gray
    Matrix seenAs;       // identity: none. How a viewer with a deficiency would see the result
    bool patterns = false;     // each family of hues also gets a texture of its own
    bool isNone() const
    {
        return correction.isIdentity() && seenAs.isIdentity() && highlight == Hue::None && !patterns;
    }
    bool operator==(const Display &other) const
    {
        return correction.m == other.correction.m && seenAs.m == other.seenAs.m && highlight == other.highlight
               && patterns == other.patterns;
    }
};

// The display transform for every image from now on; any thread may read it. Setting
// the same one again changes nothing.
void setDisplay(const Display &display);
Display display();
// Bumped by each setDisplay(): what was made for an older one is out of date.
quint64 displayVersion();

// A copy of `image` for the screen under `display`, or a null image when it would look
// the same (no transform, or a grayscale picture).
QImage forDisplay(const QImage &image, const Display &display);

// A dot plate for tuning: a shape (0 to 3) drawn in colors that differ only along the
// confusion axis of `axis`, by `contrast` (0 to 1), among dots of varying lightness.
QImage plate(Type axis, double contrast, int shape, const QSize &size, quint32 seed);
constexpr int kPlateShapes = 4;
QString shapeName(int shape);

} // namespace ColorVision
