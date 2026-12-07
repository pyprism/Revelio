// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "colorvision.h"

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QTest>

#include <cmath>

using namespace ColorVision;

namespace {

// CIELAB of an sRGB color, for color differences.
std::array<double, 3> lab(const QColor &color)
{
    const auto linear = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    const double r = linear(color.redF()), g = linear(color.greenF()), b = linear(color.blueF());
    const double x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047;
    const double y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    const double z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883;
    const auto f = [](double v) { return v > 0.008856 ? std::cbrt(v) : 7.787 * v + 16.0 / 116; };
    return {116 * f(y) - 16, 500 * (f(x) - f(y)), 200 * (f(y) - f(z))};
}

double deltaE(const QColor &a, const QColor &b)
{
    const auto p = lab(a), q = lab(b);
    return std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
}

// sRGB of a linear-light color.
QColor fromLinear(double r, double g, double b)
{
    const auto encode = [](double v) {
        v = std::clamp(v, 0.0, 1.0);
        return int(std::lround(255 * (v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055)));
    };
    return QColor(encode(r), encode(g), encode(b));
}

} // namespace

class ColorVisionTest : public QObject
{
    Q_OBJECT

private slots:
    void simulationFollowsThePublishedTable()
    {
        QVERIFY(simulation(Type::Deutan, 0.0).isIdentity());
        QVERIFY(simulation(Type::None, 1.0).isIdentity());
        const Matrix full = simulation(Type::Protan, 1.0);
        QCOMPARE(full.m[0], 0.152286f);
        QCOMPARE(full.m[1], 1.052583f);
        // Between two published severities, halfway.
        const Matrix half = simulation(Type::Deutan, 0.55);
        QVERIFY(std::abs(half.m[0] - (0.547494f + 0.498864f) / 2) < 1e-5f);
    }

    void graysStayGray()
    {
        for (const Type type : {Type::Protan, Type::Deutan, Type::Tritan}) {
            for (const double amount : {0.3, 0.7, 1.0}) {
                const Matrix m = correction(type, amount);
                for (const int v : {0, 1, 18, 64, 128, 200, 254, 255}) {
                    const QColor gray(v, v, v);
                    const QColor out = transformed(gray, m);
                    QVERIFY2(std::abs(out.red() - v) <= 1 && std::abs(out.green() - v) <= 1
                                 && std::abs(out.blue() - v) <= 1,
                             qPrintable(QStringLiteral("%1 %2 -> %3").arg(int(type)).arg(v).arg(out.name())));
                }
            }
        }
        QVERIFY(correction(Type::Deutan, 0.0).isIdentity());
    }

    void theConfusionAxisIsLost()
    {
        for (const Type type : {Type::Protan, Type::Deutan, Type::Tritan}) {
            const auto v = confusionAxis(type);
            const Matrix s = simulation(type, 1.0);
            // The tritan model is further from a true dichromat than the other two.
            const float tolerance = type == Type::Tritan ? 0.15f : 0.02f;
            for (int row = 0; row < 3; ++row) {
                const float seen = s.m[row * 3] * v[0] + s.m[row * 3 + 1] * v[1] + s.m[row * 3 + 2] * v[2];
                QVERIFY2(std::abs(seen) < tolerance, qPrintable(QString::number(seen)));
            }
        }
    }

    // Colors that differ only along a viewer's confusion axis look almost the same to
    // them; after correction they must look clearly different, to the same viewer.
    void correctionSeparatesConfusedColors_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<double>("severity");
        for (const Type type : {Type::Protan, Type::Deutan, Type::Tritan}) {
            for (const double severity : {0.6, 1.0}) {
                QTest::addRow("%d at %.1f", int(type), severity) << int(type) << severity;
            }
        }
    }
    void correctionSeparatesConfusedColors()
    {
        QFETCH(int, type);
        QFETCH(double, severity);
        const Type kind = Type(type);
        const auto v = confusionAxis(kind);
        const Matrix seen = simulation(kind, severity);
        const Matrix corrected = correction(kind, severity);
        QRandomGenerator random(7);
        double before = 0, after = 0, normal = 0;
        int pairs = 0;
        while (pairs < 200) {
            const double base[3] = {0.15 + random.generateDouble() * 0.5, 0.15 + random.generateDouble() * 0.5,
                                    0.15 + random.generateDouble() * 0.5};
            const double d = 0.12;
            const QColor a = fromLinear(base[0] + d * v[0], base[1] + d * v[1], base[2] + d * v[2]);
            const QColor b = fromLinear(base[0] - d * v[0], base[1] - d * v[1], base[2] - d * v[2]);
            normal += deltaE(a, b);
            before += deltaE(transformed(a, seen), transformed(b, seen));
            after += deltaE(transformed(transformed(a, corrected), seen), transformed(transformed(b, corrected), seen));
            ++pairs;
        }
        before /= pairs;
        after /= pairs;
        normal /= pairs;
        qInfo("type %d severity %.1f: confused pairs dE %.1f to normal vision, %.1f to the viewer, %.1f after correction",
              type, severity, normal, before, after);
        // Clearly more for everyone; for a dichromat, at least twice as much.
        QVERIFY2(after - before > 4 && (severity < 1 || after > before * 2),
                 qPrintable(QStringLiteral("%1 -> %2").arg(before).arg(after)));
    }

    void colorsHaveNames_data()
    {
        QTest::addColumn<QColor>("color");
        QTest::addColumn<QString>("name");
        QTest::newRow("red") << QColor(255, 0, 0) << "red";
        QTest::newRow("dark red") << QColor(128, 0, 0) << "dark red";
        QTest::newRow("green") << QColor(0, 160, 0) << "green";
        QTest::newRow("blue") << QColor(0, 0, 255) << "blue";
        QTest::newRow("navy") << QColor(0, 0, 128) << "dark blue";
        QTest::newRow("yellow") << QColor(255, 255, 0) << "yellow";
        QTest::newRow("orange") << QColor(255, 140, 0) << "orange";
        QTest::newRow("brown") << QColor(150, 75, 0) << "brown";
        QTest::newRow("pink") << QColor(255, 192, 203) << "pink";
        QTest::newRow("purple") << QColor(128, 0, 128) << "purple";
        QTest::newRow("magenta") << QColor(255, 0, 255) << "magenta";
        QTest::newRow("teal") << QColor(0, 128, 128) << "teal";
        QTest::newRow("olive") << QColor(128, 128, 0) << "olive";
        QTest::newRow("light blue") << QColor(173, 216, 230) << "light blue";
        QTest::newRow("white") << QColor(255, 255, 255) << "white";
        QTest::newRow("black") << QColor(0, 0, 0) << "black";
        QTest::newRow("gray") << QColor(128, 128, 128) << "gray";
        QTest::newRow("light gray") << QColor(200, 200, 200) << "light gray";
    }
    void colorsHaveNames()
    {
        QFETCH(QColor, color);
        QFETCH(QString, name);
        QCOMPARE(colorName(color), name);
    }

    void displayCopiesKeepTheImage()
    {
        QImage image(4, 1, QImage::Format_ARGB32_Premultiplied);
        image.setPixel(0, 0, qRgb(220, 30, 30));    // red
        image.setPixel(1, 0, qRgb(30, 170, 40));    // green
        image.setPixel(2, 0, qPremultiply(qRgba(220, 30, 30, 128)));
        image.setPixel(3, 0, qRgb(128, 128, 128));  // gray

        QVERIFY(forDisplay(image, ColorVision::Display()).isNull()); // nothing to do
        QImage gray(2, 2, QImage::Format_Grayscale8);
        gray.fill(90);
        QVERIFY(forDisplay(gray, ColorVision::Display{correction(Type::Deutan, 1.0), Hue::None}).isNull());

        const QImage corrected = forDisplay(image, ColorVision::Display{correction(Type::Deutan, 1.0), Hue::None});
        QCOMPARE(corrected.size(), image.size());
        QVERIFY(corrected.pixel(0, 0) != image.pixel(0, 0));
        QCOMPARE(qAlpha(corrected.pixel(2, 0)), 128);
        QCOMPARE(corrected.pixelColor(3, 0), QColor(128, 128, 128));

        ColorVision::Display reds;
        reds.highlight = Hue::Red;
        const QImage highlighted = forDisplay(image, reds);
        QCOMPARE(highlighted.pixel(0, 0), image.pixel(0, 0)); // a red keeps its color
        const QColor greenNow = highlighted.pixelColor(1, 0);
        QCOMPARE(greenNow.red(), greenNow.green()); // the green turns gray
        QCOMPARE(greenNow.green(), greenNow.blue());
    }

    void hueFamilies()
    {
        QCOMPARE(hueOf(QColor(220, 30, 30)), Hue::Red);
        QCOMPARE(hueOf(QColor(30, 170, 40)), Hue::Green);
        QCOMPARE(hueOf(QColor(0, 0, 255)), Hue::Blue);
        QCOMPARE(hueOf(QColor(150, 75, 0)), Hue::Orange); // brown is a dark orange
        QCOMPARE(hueOf(QColor(120, 120, 120)), Hue::None);
    }

    void platesAreRepeatable()
    {
        const QImage a = plate(Type::Deutan, 0.7, 2, QSize(160, 160), 5);
        const QImage b = plate(Type::Deutan, 0.7, 2, QSize(160, 160), 5);
        QCOMPARE(a, b);
        QVERIFY(a != plate(Type::Deutan, 0.7, 1, QSize(160, 160), 5));
        QCOMPARE(qAlpha(a.pixel(0, 0)), 0); // outside the disc
    }

    void everyDisplayFieldBumpsTheVersion()
    {
        ColorVision::Display none;
        setDisplay(none);
        for (int field = 0; field < 3; ++field) {
            ColorVision::Display shown;
            if (field == 0)
                shown.patterns = true;
            else if (field == 1)
                shown.seenAs = simulation(Type::Deutan, 1.0);
            else
                shown.highlight = Hue::Red;
            QVERIFY(!shown.isNone());
            const quint64 before = displayVersion();
            setDisplay(shown);
            QVERIFY2(displayVersion() != before, qPrintable(QString::number(field)));
            setDisplay(none);
        }
    }

    void simulationShowsWhatAViewerSees()
    {
        QImage image(2, 1, QImage::Format_RGB32);
        image.setPixel(0, 0, qRgb(200, 60, 40));
        image.setPixel(1, 0, qRgb(60, 140, 40));
        ColorVision::Display seen;
        seen.seenAs = simulation(Type::Protan, 1.0);
        const QImage out = forDisplay(image, seen);
        QVERIFY(!out.isNull());
        // Red and green are much closer for a protan than they are.
        QVERIFY(deltaE(QColor(out.pixel(0, 0)), QColor(out.pixel(1, 0))) * 2
                < deltaE(QColor(image.pixel(0, 0)), QColor(image.pixel(1, 0))));
        // Corrected first, then seen: the picture of the correction as that viewer gets it.
        ColorVision::Display both = seen;
        both.correction = correction(Type::Protan, 1.0);
        const QImage checked = forDisplay(image, both);
        QVERIFY(deltaE(QColor(checked.pixel(0, 0)), QColor(checked.pixel(1, 0)))
                > deltaE(QColor(out.pixel(0, 0)), QColor(out.pixel(1, 0))));
    }

    void patternsMarkEachFamilyInItsOwnWay()
    {
        QImage image(24, 12, QImage::Format_RGB32);
        for (int y = 0; y < 12; ++y) {
            for (int x = 0; x < 24; ++x)
                image.setPixel(x, y, x < 8 ? qRgb(200, 40, 40) : x < 16 ? qRgb(40, 60, 200) : qRgb(128, 128, 128));
        }
        ColorVision::Display shown;
        shown.patterns = true;
        const QImage out = forDisplay(image, shown);
        QVERIFY(!out.isNull());
        auto mask = [&](int from) {
            QString bits;
            for (int y = 0; y < 12; ++y) {
                for (int x = from; x < from + 8; ++x)
                    bits += out.pixel(x, y) != image.pixel(x, y) ? '1' : '0';
            }
            return bits;
        };
        QVERIFY(mask(0).contains('1'));
        QVERIFY(mask(8).contains('1'));
        QVERIFY(mask(0) != mask(8)); // red and blue are marked differently
        QVERIFY(!mask(16).contains('1')); // grays are left alone
        // The marks darken, and nothing else changes.
        for (int y = 0; y < 12; ++y) {
            for (int x = 0; x < 8; ++x)
                QVERIFY(qRed(out.pixel(x, y)) <= qRed(image.pixel(x, y)));
        }
    }

    void everyFamilyHasATextureOfItsOwn()
    {
        // One color for each family, away from the borders between them.
        const QColor colors[] = {QColor(210, 50, 40), QColor(230, 140, 40), QColor(230, 210, 50), QColor(140, 200, 50),
                                 QColor(40, 160, 70), QColor(40, 190, 200), QColor(50, 80, 210), QColor(150, 60, 190)};
        QSet<QString> seen;
        for (int family = 0; family < kHueCount; ++family) {
            QCOMPARE(int(hueOf(colors[family])), family);
            QImage image(12, 12, QImage::Format_RGB32);
            image.fill(colors[family].rgb());
            ColorVision::Display shown;
            shown.patterns = true;
            const QImage out = forDisplay(image, shown);
            QString bits;
            for (int y = 0; y < 12; ++y) {
                for (int x = 0; x < 12; ++x)
                    bits += out.pixel(x, y) != image.pixel(x, y) ? '1' : '0';
            }
            QVERIFY2(bits.contains('1'), qPrintable(QString::number(family)));
            QVERIFY2(!seen.contains(bits), qPrintable(QString("family %1 repeats another").arg(family)));
            seen.insert(bits);
        }
    }

    void displayCost()
    {
        QImage image(2560, 1600, QImage::Format_RGB32);
        QRandomGenerator random(3);
        for (int y = 0; y < image.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x)
                line[x] = random.generate() | 0xff000000u;
        }
        const ColorVision::Display corrected{correction(Type::Deutan, 0.8), Hue::None};
        ColorVision::Display both = corrected;
        both.highlight = Hue::Green;
        forDisplay(image, both); // builds the hue table once
        for (const auto &[what, display] : {std::pair{"correction", corrected}, std::pair{"correction and highlight", both}}) {
            QElapsedTimer timer;
            timer.start();
            const QImage out = forDisplay(image, display);
            qInfo("%s of 2560x1600: %lld ms", what, timer.elapsed());
            QVERIFY(!out.isNull());
        }
    }
};

QTEST_MAIN(ColorVisionTest)
#include "tst_colorvision.moc"
