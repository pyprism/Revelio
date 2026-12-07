// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "colorvision.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QVector3D>

#include <atomic>
#include <cmath>
#include <mutex>

namespace ColorVision {

namespace {

constexpr double kPi = 3.14159265358979323846;
using Rows = std::array<float, 9>;

// Machado, Oliveira and Fernandes (2009), "A Physiologically-based Model for Simulation
// of Color Vision Deficiency", IEEE TVCG 15(6), doi:10.1109/TVCG.2009.113: the
// published matrices for severities 0.0, 0.1, ..., 1.0, over linear RGB.
constexpr std::array<Rows, 11> kProtan{{
    {1.000000f, 0.000000f, -0.000000f, 0.000000f, 1.000000f, 0.000000f, -0.000000f, -0.000000f, 1.000000f},
    {0.856167f, 0.182038f, -0.038205f, 0.029342f, 0.955115f, 0.015544f, -0.002880f, -0.001563f, 1.004443f},
    {0.734766f, 0.334872f, -0.069637f, 0.051840f, 0.919198f, 0.028963f, -0.004928f, -0.004209f, 1.009137f},
    {0.630323f, 0.465641f, -0.095964f, 0.069181f, 0.890046f, 0.040773f, -0.006308f, -0.007724f, 1.014032f},
    {0.539009f, 0.579343f, -0.118352f, 0.082546f, 0.866121f, 0.051332f, -0.007136f, -0.011959f, 1.019095f},
    {0.458064f, 0.679578f, -0.137642f, 0.092785f, 0.846313f, 0.060902f, -0.007494f, -0.016807f, 1.024301f},
    {0.385450f, 0.769005f, -0.154455f, 0.100526f, 0.829802f, 0.069673f, -0.007442f, -0.022190f, 1.029632f},
    {0.319627f, 0.849633f, -0.169261f, 0.106241f, 0.815969f, 0.077790f, -0.007025f, -0.028051f, 1.035076f},
    {0.259411f, 0.923008f, -0.182420f, 0.110296f, 0.804340f, 0.085364f, -0.006276f, -0.034346f, 1.040622f},
    {0.203876f, 0.990338f, -0.194214f, 0.112975f, 0.794542f, 0.092483f, -0.005222f, -0.041043f, 1.046265f},
    {0.152286f, 1.052583f, -0.204868f, 0.114503f, 0.786281f, 0.099216f, -0.003882f, -0.048116f, 1.051998f},
}};
constexpr std::array<Rows, 11> kDeutan{{
    {1.000000f, 0.000000f, -0.000000f, 0.000000f, 1.000000f, 0.000000f, -0.000000f, -0.000000f, 1.000000f},
    {0.866435f, 0.177704f, -0.044139f, 0.049567f, 0.939063f, 0.011370f, -0.003453f, 0.007233f, 0.996220f},
    {0.760729f, 0.319078f, -0.079807f, 0.090568f, 0.889315f, 0.020117f, -0.006027f, 0.013325f, 0.992702f},
    {0.675425f, 0.433850f, -0.109275f, 0.125303f, 0.847755f, 0.026942f, -0.007950f, 0.018572f, 0.989378f},
    {0.605511f, 0.528560f, -0.134071f, 0.155318f, 0.812366f, 0.032316f, -0.009376f, 0.023176f, 0.986200f},
    {0.547494f, 0.607765f, -0.155259f, 0.181692f, 0.781742f, 0.036566f, -0.010410f, 0.027275f, 0.983136f},
    {0.498864f, 0.674741f, -0.173604f, 0.205199f, 0.754872f, 0.039929f, -0.011131f, 0.030969f, 0.980162f},
    {0.457771f, 0.731899f, -0.189670f, 0.226409f, 0.731012f, 0.042579f, -0.011595f, 0.034333f, 0.977261f},
    {0.422823f, 0.781057f, -0.203881f, 0.245752f, 0.709602f, 0.044646f, -0.011843f, 0.037423f, 0.974421f},
    {0.392952f, 0.823610f, -0.216562f, 0.263559f, 0.690210f, 0.046232f, -0.011910f, 0.040281f, 0.971630f},
    {0.367322f, 0.860646f, -0.227968f, 0.280085f, 0.672501f, 0.047413f, -0.011820f, 0.042940f, 0.968881f},
}};
constexpr std::array<Rows, 11> kTritan{{
    {1.000000f, 0.000000f, -0.000000f, 0.000000f, 1.000000f, 0.000000f, -0.000000f, -0.000000f, 1.000000f},
    {0.926670f, 0.092514f, -0.019184f, 0.021191f, 0.964503f, 0.014306f, 0.008437f, 0.054813f, 0.936750f},
    {0.895720f, 0.133330f, -0.029050f, 0.029997f, 0.945400f, 0.024603f, 0.013027f, 0.104707f, 0.882266f},
    {0.905871f, 0.127791f, -0.033662f, 0.026856f, 0.941251f, 0.031893f, 0.013410f, 0.148296f, 0.838294f},
    {0.948035f, 0.089490f, -0.037526f, 0.014364f, 0.946792f, 0.038844f, 0.010853f, 0.193991f, 0.795156f},
    {1.017277f, 0.027029f, -0.044306f, -0.006113f, 0.958479f, 0.047634f, 0.006379f, 0.248708f, 0.744913f},
    {1.104996f, -0.046633f, -0.058363f, -0.032137f, 0.971635f, 0.060503f, 0.001336f, 0.317922f, 0.680742f},
    {1.193214f, -0.109812f, -0.083402f, -0.058496f, 0.979410f, 0.079086f, -0.002346f, 0.403492f, 0.598854f},
    {1.257728f, -0.139648f, -0.118081f, -0.078003f, 0.975409f, 0.102594f, -0.003316f, 0.501214f, 0.502102f},
    {1.278864f, -0.125333f, -0.153531f, -0.084748f, 0.957674f, 0.127074f, -0.000989f, 0.601151f, 0.399838f},
    {1.255528f, -0.076749f, -0.178779f, -0.078411f, 0.930809f, 0.147602f, 0.004733f, 0.691367f, 0.303900f},
}};

Matrix multiply(const Matrix &a, const Matrix &b)
{
    Matrix out;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            float sum = 0;
            for (int k = 0; k < 3; ++k)
                sum += a.m[r * 3 + k] * b.m[k * 3 + c];
            out.m[r * 3 + c] = sum;
        }
    }
    return out;
}

// 8-bit sRGB to linear light, and back from linear light quantized to 1/4095.
struct Tables
{
    std::array<float, 256> toLinear{};
    std::array<quint8, 4096> toSrgb{};
    Tables()
    {
        for (int i = 0; i < 256; ++i) {
            const double v = i / 255.0;
            toLinear[i] = float(v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4));
        }
        for (int i = 0; i < 4096; ++i) {
            const double v = i / 4095.0;
            const double s = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
            toSrgb[i] = quint8(std::lround(std::clamp(s, 0.0, 1.0) * 255));
        }
    }
};
const Tables &tables()
{
    static const Tables t;
    return t;
}
inline quint8 encode(float linear)
{
    return tables().toSrgb[std::lround(std::clamp(linear, 0.0f, 1.0f) * 4095.0f)];
}

// Whether the pixel at x, y carries the mark of a hue family: a texture of its own for each,
// so that families can be told apart without seeing their colors.
bool marked(int family, int x, int y)
{
    switch (family) {
    case 0: return y % 6 == 0;                                   // red: horizontal lines
    case 1: return x % 6 == 0;                                   // orange: vertical lines
    case 2: return (x + y) % 6 == 0;                             // yellow: diagonal /
    case 3: return ((x - y) % 6 + 6) % 6 == 0;                   // yellow-green: the other diagonal
    case 4: return x % 6 < 2 && y % 6 < 2;                       // green: small squares
    case 5: return x % 6 == 0 || y % 6 == 0;                     // cyan: grid
    case 6: return (x % 6 == 0 && y % 3 != 0) || (y % 6 == 3 && x % 3 != 0); // blue: broken lines
    default: return (x + y) % 3 == 0;                            // purple: fine diagonal
    }
}

struct Lch
{
    double l = 0, c = 0, h = 0; // h in degrees, 0 to 360
};
Lch lchOf(int red, int green, int blue)
{
    const Tables &t = tables();
    const double r = t.toLinear[red], g = t.toLinear[green], b = t.toLinear[blue];
    const double x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047;
    const double y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    const double z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883;
    const auto f = [](double v) {
        constexpr double d = 6.0 / 29.0;
        return v > d * d * d ? std::cbrt(v) : v / (3 * d * d) + 4.0 / 29.0;
    };
    const double fx = f(x), fy = f(y), fz = f(z);
    const double a = 500 * (fx - fy), bb = 200 * (fy - fz);
    double h = std::atan2(bb, a) * 180.0 / kPi;
    if (h < 0)
        h += 360;
    return {116 * fy - 16, std::hypot(a, bb), h};
}

constexpr double kNeutralChroma = 8.0;

Hue hueFamily(const Lch &lch)
{
    if (lch.c < kNeutralChroma)
        return Hue::None;
    // Hue angles in CIELAB of the colors that name each family: red 40, orange 60,
    // yellow 103, yellow-green 127, green 136, cyan 196, blue 306, violet 312, purple 328.
    const double h = lch.h;
    if (h >= 345 || h < 50)
        return Hue::Red;
    if (h < 75)
        return Hue::Orange;
    if (h < 112)
        return Hue::Yellow;
    if (h < 130)
        return Hue::YellowGreen;
    if (h < 170)
        return Hue::Green;
    if (h < 215)
        return Hue::Cyan;
    if (h < 310)
        return Hue::Blue;
    return Hue::Purple;
}

// The family of every color, 6 bits a channel, for the highlight.
const std::array<qint8, 64 * 64 * 64> &hueTable()
{
    static std::array<qint8, 64 * 64 * 64> table;
    static std::once_flag once;
    std::call_once(once, [] {
        for (int r = 0; r < 64; ++r) {
            for (int g = 0; g < 64; ++g) {
                for (int b = 0; b < 64; ++b)
                    table[(r << 12) | (g << 6) | b] = qint8(hueFamily(lchOf(r * 4 + 2, g * 4 + 2, b * 4 + 2)));
            }
        }
    });
    return table;
}

QMutex &displayMutex()
{
    static QMutex mutex;
    return mutex;
}
Display &currentDisplay()
{
    static Display value;
    return value;
}
std::atomic<quint64> &versionCounter()
{
    static std::atomic<quint64> counter{1};
    return counter;
}

} // namespace

bool Matrix::isIdentity() const
{
    static const std::array<float, 9> identity{1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (int i = 0; i < 9; ++i) {
        if (std::abs(m[i] - identity[i]) > 1e-6f)
            return false;
    }
    return true;
}

Matrix simulation(Type type, double severity)
{
    const std::array<Rows, 11> *table = type == Type::Protan   ? &kProtan
                                        : type == Type::Deutan ? &kDeutan
                                        : type == Type::Tritan ? &kTritan
                                                               : nullptr;
    if (!table)
        return {};
    // Between two published severities, linearly, as the authors suggest.
    const double s = std::clamp(severity, 0.0, 1.0) * 10;
    const int low = std::min(int(s), 9);
    const float t = float(s - low);
    Matrix out;
    for (int i = 0; i < 9; ++i)
        out.m[i] = (*table)[low][i] * (1 - t) + (*table)[low + 1][i] * t;
    return out;
}

Matrix correction(Type type, double amount)
{
    if (type == Type::None || amount <= 0)
        return {};
    // Daltonization: the error a viewer makes, what they lose of a color, is added back
    // through `shift` into what they see. For deutans the matrix of Fidaner, Lin and
    // Ozguven (2005). For protans and tritans, matrices searched for the most separation
    // of colors on the viewer's confusion lines, as the viewer sees them (severities 0.6
    // and 1), for no more change to other colors than Fidaner's: on pairs not used in the
    // search, about 40% more for protans and 45 to 90% more for tritans, whom Fidaner's
    // matrix does not help at moderate severity.
    const Matrix simulated = simulation(type, amount);
    Matrix error; // identity minus the simulation
    for (int i = 0; i < 9; ++i)
        error.m[i] = (i % 4 == 0 ? 1.0f : 0.0f) - simulated.m[i];
    const Matrix shift = type == Type::Protan   ? Matrix{{0.00f, 0.43f, -0.81f, 0.30f, 1.00f, -1.98f, 0.70f, -0.40f, 1.54f}}
                         : type == Type::Tritan ? Matrix{{1.40f, -0.40f, 1.10f, 0.00f, 1.40f, 0.30f, -0.34f, -0.54f, 0.40f}}
                                                : Matrix{{0, 0, 0, 0.7f, 1, 0, 0.7f, 0, 1}};
    Matrix out = multiply(shift, error);
    for (int i = 0; i < 9; i += 4)
        out.m[i] += 1;
    return out;
}

std::array<float, 3> confusionAxis(Type type)
{
    // The direction a dichromat's simulation shrinks most: the eigenvector of S^T S with
    // the smallest eigenvalue, found by inverse iteration. (The published matrices are
    // close to singular, not exactly.)
    const Matrix s = simulation(type, 1.0);
    double a[3][3];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            double sum = r == c ? 1e-9 : 0.0;
            for (int k = 0; k < 3; ++k)
                sum += double(s.m[k * 3 + r]) * s.m[k * 3 + c];
            a[r][c] = sum;
        }
    }
    const auto det = [](const double m[3][3]) {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
               + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    };
    const double d = det(a);
    std::array<double, 3> x{1, 1, 1};
    for (int iteration = 0; iteration < 60 && std::abs(d) > 0; ++iteration) {
        std::array<double, 3> y{};
        for (int col = 0; col < 3; ++col) { // Cramer's rule for a y = x
            double m[3][3];
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c)
                    m[r][c] = c == col ? x[r] : a[r][c];
            }
            y[col] = det(m) / d;
        }
        const double norm = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
        if (norm == 0)
            break;
        x = {y[0] / norm, y[1] / norm, y[2] / norm};
    }
    return {float(x[0]), float(x[1]), float(x[2])};
}

QColor transformed(const QColor &color, const Matrix &matrix)
{
    const Tables &t = tables();
    const QRgb rgb = color.rgb();
    const float r = t.toLinear[qRed(rgb)], g = t.toLinear[qGreen(rgb)], b = t.toLinear[qBlue(rgb)];
    const auto &m = matrix.m;
    return QColor(encode(m[0] * r + m[1] * g + m[2] * b), encode(m[3] * r + m[4] * g + m[5] * b),
                  encode(m[6] * r + m[7] * g + m[8] * b), color.alpha());
}

Hue hueOf(const QColor &color)
{
    const QRgb rgb = color.rgb();
    return hueFamily(lchOf(qRed(rgb), qGreen(rgb), qBlue(rgb)));
}

QString hueName(Hue hue)
{
    switch (hue) {
    case Hue::Red: return QCoreApplication::translate("ColorVision", "red");
    case Hue::Orange: return QCoreApplication::translate("ColorVision", "orange");
    case Hue::Yellow: return QCoreApplication::translate("ColorVision", "yellow");
    case Hue::YellowGreen: return QCoreApplication::translate("ColorVision", "yellow-green");
    case Hue::Green: return QCoreApplication::translate("ColorVision", "green");
    case Hue::Cyan: return QCoreApplication::translate("ColorVision", "cyan");
    case Hue::Blue: return QCoreApplication::translate("ColorVision", "blue");
    case Hue::Purple: return QCoreApplication::translate("ColorVision", "purple");
    case Hue::None: break;
    }
    return QCoreApplication::translate("ColorVision", "gray");
}

QString colorName(const QColor &color)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("ColorVision", text); };
    const QRgb rgb = color.rgb();
    const Lch lch = lchOf(qRed(rgb), qGreen(rgb), qBlue(rgb));
    const Hue hue = hueFamily(lch);
    if (hue == Hue::None) {
        if (lch.l < 15)
            return tr("black");
        if (lch.l > 93)
            return tr("white");
        return lch.l < 35 ? tr("dark gray") : lch.l > 70 ? tr("light gray") : tr("gray");
    }
    // Names of their own, which people use rather than a modified hue.
    const bool reddish = hue == Hue::Red || hue == Hue::Purple;
    if (reddish && lch.l > 65 && lch.c < 60)
        return tr("pink");
    if (hue == Hue::Orange && lch.l < 50)
        return lch.l < 25 ? tr("dark brown") : tr("brown");
    if ((hue == Hue::Orange || hue == Hue::Yellow) && lch.l > 60 && lch.c < 35)
        return tr("beige");
    if ((hue == Hue::Yellow || hue == Hue::YellowGreen) && lch.l < 56)
        return lch.l < 30 ? tr("dark olive") : tr("olive");
    if (hue == Hue::Cyan && lch.l < 55)
        return lch.l < 30 ? tr("dark teal") : tr("teal");
    QString base = hue == Hue::Purple && lch.l >= 55 ? tr("magenta") : hueName(hue);
    // Pale colors are light, not grayish; a vivid blue or purple is dark by lightness
    // alone, but not by name.
    if (lch.c < 20 && lch.l <= 75)
        base = tr("grayish %1").arg(base);
    if (lch.l < 27 || (lch.l < 35 && lch.c < 60))
        return tr("dark %1").arg(base);
    if (lch.l > 80 && lch.c < 45)
        return tr("light %1").arg(base);
    return base;
}

void setDisplay(const Display &display)
{
    {
        const QMutexLocker locker(&displayMutex());
        if (currentDisplay() == display)
            return;
        currentDisplay() = display;
    }
    ++versionCounter();
}

Display display()
{
    const QMutexLocker locker(&displayMutex());
    return currentDisplay();
}

quint64 displayVersion()
{
    return versionCounter();
}

QImage forDisplay(const QImage &image, const Display &display)
{
    if (image.isNull() || display.isNone() || image.isGrayscale())
        return {}; // grays stay gray under either transform
    QImage source = image;
    const QImage::Format format = image.format();
    if (format != QImage::Format_RGB32 && format != QImage::Format_ARGB32
        && format != QImage::Format_ARGB32_Premultiplied)
        source = image.convertToFormat(image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied
                                                               : QImage::Format_RGB32);
    const bool premultiplied = source.format() == QImage::Format_ARGB32_Premultiplied;
    QImage out(source.size(), source.format());
    if (out.isNull())
        return {};
    out.setColorSpace(source.colorSpace());
    out.setDevicePixelRatio(source.devicePixelRatio());

    const Tables &t = tables();
    // Corrected first, then as a viewer with a deficiency would see it (a check of the correction).
    const Matrix combined = multiply(display.seenAs, display.correction);
    const auto &m = combined.m;
    const bool correct = !combined.isIdentity();
    const bool textured = display.patterns;
    const auto *texture = textured ? hueTable().data() : nullptr;
    const qint8 keep = qint8(display.highlight);
    const auto *families = display.highlight != Hue::None ? hueTable().data() : nullptr;
    for (int y = 0; y < source.height(); ++y) {
        const auto *in = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        auto *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            QRgb p = in[x];
            const int alpha = qAlpha(p);
            if (alpha == 0) {
                line[x] = p;
                continue;
            }
            if (premultiplied && alpha < 255)
                p = qUnpremultiply(p);
            const int r8 = qRed(p), g8 = qGreen(p), b8 = qBlue(p);
            const float r = t.toLinear[r8], g = t.toLinear[g8], b = t.toLinear[b8];
            QRgb result;
            if (families && families[((r8 >> 2) << 12) | ((g8 >> 2) << 6) | (b8 >> 2)] != keep) {
                const quint8 v = encode(0.2126f * r + 0.7152f * g + 0.0722f * b);
                result = qRgba(v, v, v, alpha);
            } else if (correct) {
                result = qRgba(encode(m[0] * r + m[1] * g + m[2] * b), encode(m[3] * r + m[4] * g + m[5] * b),
                               encode(m[6] * r + m[7] * g + m[8] * b), alpha);
            } else {
                result = p;
            }
            if (texture) { // the family of the original color, so that correction cannot change it
                const qint8 family = texture[((r8 >> 2) << 12) | ((g8 >> 2) << 6) | (b8 >> 2)];
                if (family >= 0 && marked(family, x, y))
                    result = qRgba(qRed(result) * 5 / 8, qGreen(result) * 5 / 8, qBlue(result) * 5 / 8, alpha);
            }
            line[x] = premultiplied && alpha < 255 ? qPremultiply(result) : result;
        }
    }
    return out;
}

QString shapeName(int shape)
{
    switch (shape) {
    case 0: return QCoreApplication::translate("ColorVision", "circle");
    case 1: return QCoreApplication::translate("ColorVision", "square");
    case 2: return QCoreApplication::translate("ColorVision", "triangle");
    default: return QCoreApplication::translate("ColorVision", "cross");
    }
}

QImage plate(Type axis, double contrast, int shape, const QSize &size, quint32 seed)
{
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    if (size.isEmpty())
        return out;
    const double side = qMin(size.width(), size.height());
    const QPointF centre(size.width() / 2.0, size.height() / 2.0);

    // The figure, as a mask the size of the plate.
    QImage mask(size, QImage::Format_Grayscale8);
    mask.fill(0);
    {
        QPainter painter(&mask);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        const double r = side * 0.26;
        QPainterPath path;
        switch (shape % kPlateShapes) {
        case 0:
            path.addEllipse(centre, r, r);
            break;
        case 1:
            path.addRect(QRectF(centre.x() - r * 0.9, centre.y() - r * 0.9, r * 1.8, r * 1.8));
            break;
        case 2:
            path.moveTo(centre.x(), centre.y() - r * 1.1);
            path.lineTo(centre.x() + r * 1.05, centre.y() + r * 0.8);
            path.lineTo(centre.x() - r * 1.05, centre.y() + r * 0.8);
            path.closeSubpath();
            break;
        default:
            path.addRect(QRectF(centre.x() - r, centre.y() - r * 0.33, r * 2, r * 0.66));
            path.addRect(QRectF(centre.x() - r * 0.33, centre.y() - r, r * 0.66, r * 2));
            path.setFillRule(Qt::WindingFill);
            break;
        }
        painter.drawPath(path);
    }

    // Colors on either side of a mid gray along the axis this viewer cannot see.
    const std::array<float, 3> v = confusionAxis(axis);
    const float base = 0.22f;
    float reach = 1.0f;
    for (const float component : v) {
        if (std::abs(component) > 1e-4f)
            reach = std::min(reach, base / std::abs(component));
    }
    const float delta = float(std::clamp(contrast, 0.0, 1.0)) * reach * 0.95f;

    // Dots of random sizes, packed without overlapping, inside a disc.
    QRandomGenerator random(seed);
    const double plateRadius = side * 0.48;
    const double cell = side * 0.04;
    const int columns = int(size.width() / cell) + 1;
    QVector<QVector<QVector3D>> grid(columns * (int(size.height() / cell) + 1));
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    for (int attempt = 0; attempt < 9000; ++attempt) {
        const double radius = side * (0.010 + random.generateDouble() * 0.022);
        const double angle = random.generateDouble() * 2 * kPi;
        const double distance = std::sqrt(random.generateDouble()) * (plateRadius - radius);
        const QPointF at = centre + QPointF(std::cos(angle), std::sin(angle)) * distance;
        const int cx = int(at.x() / cell), cy = int(at.y() / cell);
        bool free = true;
        for (int gy = cy - 2; gy <= cy + 2 && free; ++gy) {
            for (int gx = cx - 2; gx <= cx + 2 && free; ++gx) {
                if (gx < 0 || gy < 0 || gx >= columns || gy * columns + gx >= grid.size())
                    continue;
                for (const QVector3D &dot : grid[gy * columns + gx]) {
                    if (std::hypot(dot.x() - at.x(), dot.y() - at.y()) < dot.z() + radius + side * 0.004) {
                        free = false;
                        break;
                    }
                }
            }
        }
        if (!free)
            continue;
        grid[cy * columns + cx].append(QVector3D(float(at.x()), float(at.y()), float(radius)));
        const bool inside = qGray(mask.pixel(qBound(0, int(at.x()), size.width() - 1),
                                             qBound(0, int(at.y()), size.height() - 1))) > 127;
        // Lightness that varies from dot to dot, so that it gives the figure away.
        const float light = 0.62f + float(random.generateDouble()) * 0.76f;
        const float sign = inside ? 1.0f : -1.0f;
        const auto channel = [&](int i) { return encode((base + sign * delta * v[i]) * light); };
        painter.setBrush(QColor(channel(0), channel(1), channel(2)));
        painter.drawEllipse(at, radius, radius);
    }
    return out;
}

} // namespace ColorVision
