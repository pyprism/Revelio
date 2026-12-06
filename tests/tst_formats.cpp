// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "batch.h"
#include "extraformats.h"
#include "imagefilter.h"
#include "imageloader.h"
#include "metadata.h"
#include "playlist.h"
#include "tools.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <ImageIO/ImageIO.h>
#endif

// The formats beyond Qt's own plugins.
class FormatTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    // ------------------------------------------------------------ file builders

    static void put32(QByteArray &data, int offset, quint32 value)
    {
        for (int i = 0; i < 4; ++i)
            data[offset + i] = char((value >> (8 * i)) & 255);
    }
    static void put16be(QByteArray &data, quint16 value) { data.append(char(value >> 8)); data.append(char(value & 255)); }
    static void put32be(QByteArray &data, quint32 value)
    {
        for (int i = 3; i >= 0; --i)
            data.append(char((value >> (8 * i)) & 255));
    }

    // A DDS header; the caller appends the pixels.
    static QByteArray ddsHeader(int width, int height, quint32 pixelFlags, quint32 fourCC, quint32 bits = 0,
                                quint32 r = 0, quint32 g = 0, quint32 b = 0, quint32 a = 0)
    {
        QByteArray data(128, '\0');
        data.replace(0, 4, "DDS ");
        put32(data, 4, 124);
        put32(data, 8, 0x1007);
        put32(data, 12, quint32(height));
        put32(data, 16, quint32(width));
        put32(data, 76, 32);
        put32(data, 80, pixelFlags);
        put32(data, 84, fourCC);
        put32(data, 88, bits);
        put32(data, 92, r);
        put32(data, 96, g);
        put32(data, 100, b);
        put32(data, 104, a);
        return data;
    }
    static QByteArray bc1Block(quint16 c0, quint16 c1, quint32 indices)
    {
        QByteArray block(8, '\0');
        block[0] = char(c0 & 255); block[1] = char(c0 >> 8);
        block[2] = char(c1 & 255); block[3] = char(c1 >> 8);
        put32(block, 4, indices);
        return block;
    }
    static constexpr quint32 kDxt1 = 0x31545844, kDxt5 = 0x35545844, kDx10 = 0x30315844;

    static QByteArray hdrHeader(const QByteArray &resolution)
    {
        return "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n" + resolution + "\n";
    }

    // A Photoshop file: `planes` are the channels, each width*height samples.
    static QByteArray psd(int width, int height, int mode, int depth, const QList<QByteArray> &planes,
                          bool rle = false)
    {
        QByteArray data("8BPS");
        put16be(data, 1);
        data.append(QByteArray(6, '\0'));
        put16be(data, quint16(planes.size()));
        put32be(data, quint32(height));
        put32be(data, quint32(width));
        put16be(data, quint16(depth));
        put16be(data, quint16(mode));
        put32be(data, 0); // color mode data
        put32be(data, 0); // image resources
        put32be(data, 0); // layers and masks
        put16be(data, rle ? 1 : 0);
        const int row = width * depth / 8;
        if (!rle) {
            for (const QByteArray &plane : planes)
                data += plane;
            return data;
        }
        // PackBits: every row as literals, or one run if all bytes are equal.
        QByteArray table, body;
        for (const QByteArray &plane : planes) {
            for (int y = 0; y < height; ++y) {
                const QByteArray line = plane.mid(y * row, row);
                QByteArray coded;
                if (line.count(line[0]) == line.size() && line.size() <= 128 && line.size() > 1) {
                    coded.append(char(1 - line.size()));
                    coded.append(line[0]);
                } else {
                    coded.append(char(line.size() - 1));
                    coded += line;
                }
                put16be(table, quint16(coded.size()));
                body += coded;
            }
        }
        return data + table + body;
    }

    // An 8-bit RGB Photoshop file from rows already coded with PackBits, channel by channel.
    static QByteArray psdCoded(int width, int height, const QList<QByteArray> &rows)
    {
        QByteArray data("8BPS");
        put16be(data, 1);
        data.append(QByteArray(6, '\0'));
        put16be(data, quint16(rows.size() / height));
        put32be(data, quint32(height));
        put32be(data, quint32(width));
        put16be(data, 8);
        put16be(data, 3);
        put32be(data, 0);
        put32be(data, 0);
        put32be(data, 0);
        put16be(data, 1);
        QByteArray body;
        for (const QByteArray &row : rows) {
            put16be(data, quint16(row.size()));
            body += row;
        }
        return data + body;
    }
    // 300 equal bytes in the fewest PackBits can take: runs of 128, 128 and 44.
    static QByteArray wideRun(char value)
    {
        return QByteArray("\x81") + value + "\x81" + value + "\xD5" + value;
    }

    // A TIFF that holds a camera-style JPEG preview in its second directory, with the
    // orientation of the camera (6 = rotate clockwise to show upright).
    static QByteArray rawLikeFile(const QImage &preview, int orientation)
    {
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        preview.save(&buffer, "JPEG", 95);
        auto le16 = [](QByteArray &d, quint16 v) { d.append(char(v & 255)); d.append(char(v >> 8)); };
        auto le32 = [](QByteArray &d, quint32 v) { for (int i = 0; i < 4; ++i) d.append(char((v >> (8 * i)) & 255)); };
        auto entry = [&](QByteArray &d, quint16 tag, quint16 type, quint32 count, quint32 value) {
            le16(d, tag); le16(d, type); le32(d, count); le32(d, value);
        };
        QByteArray tiff("II");
        le16(tiff, 42);
        le32(tiff, 8);
        // IFD0 at 8: Make (ASCII) is skipped; Orientation only.
        le16(tiff, 1);
        entry(tiff, 0x0112, 3, 1, quint32(orientation));
        const quint32 ifd1 = 8 + 2 + 12 + 4;
        le32(tiff, ifd1);
        // IFD1: JPEG thumbnail.
        le16(tiff, 3);
        entry(tiff, 0x0103, 3, 1, 6);
        const quint32 jpegAt = ifd1 + 2 + 3 * 12 + 4;
        entry(tiff, 0x0201, 4, 1, jpegAt);
        entry(tiff, 0x0202, 4, 1, quint32(jpeg.size()));
        le32(tiff, 0);
        return tiff + jpeg;
    }

    static bool write(const QString &path, const QByteArray &data)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        initializeMetadata();
    }

    // ------------------------------------------------------------ DDS

    void ddsBc1DecodesBothColorModes()
    {
        QString error;
        // Two blocks side by side: opaque (c0 > c1), then with transparency (c0 <= c1).
        QByteArray data = ddsHeader(8, 4, 4, kDxt1);
        data += bc1Block(0xF800, 0x001F, 0x00000000); // all index 0: red
        data += bc1Block(0x001F, 0xF800, 0xFFFFFFFF); // c0 <= c1, all index 3: transparent
        const QImage image = ExtraFormats::readDds(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(8, 4));
        QCOMPARE(image.pixelColor(0, 0), QColor(255, 0, 0));
        QCOMPARE(image.pixelColor(3, 3), QColor(255, 0, 0));
        QCOMPARE(image.pixelColor(5, 1).alpha(), 0);

        // Indices 1, 2 and 3 of an opaque block.
        data = ddsHeader(4, 4, 4, kDxt1) + bc1Block(0xF800, 0x001F, 0xE4E4E4E4 & 0xFFFFFFFF);
        // 0xE4 = 11 10 01 00 in pairs from the low end: indices 0,1,2,3 per row
        const QImage mixed = ExtraFormats::readDds(data, &error);
        QVERIFY2(!mixed.isNull(), qPrintable(error));
        QCOMPARE(mixed.pixelColor(0, 0), QColor(255, 0, 0));             // index 0: c0
        QCOMPARE(mixed.pixelColor(1, 0), QColor(0, 0, 255));             // index 1: c1
        QCOMPARE(mixed.pixelColor(2, 0), QColor(170, 0, 85));            // index 2: (2*c0 + c1) / 3
        QCOMPARE(mixed.pixelColor(3, 0), QColor(85, 0, 170));            // index 3: (c0 + 2*c1) / 3
    }

    void ddsBc3KeepsTheAlphaGradient()
    {
        QString error;
        QByteArray block(16, '\0');
        block[0] = char(255);  // alpha end points: 255 and 0 -> eight steps
        block[1] = char(0);
        // alpha indices: pixel 0 -> 0 (255), pixel 1 -> 7 (0); the rest 0
        block[2] = char(0x08); // 3 bits per pixel: pixel 0 = 000 (255), pixel 1 = 001 (the second end point, 0)
        block.replace(8, 8, bc1Block(0xFFFF, 0xFFFF, 0));
        const QImage image = ExtraFormats::readDds(ddsHeader(4, 4, 4, kDxt5) + block, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 0).alpha(), 255);
        QCOMPARE(image.pixelColor(1, 0).alpha(), 0);
        QCOMPARE(image.pixelColor(0, 0).red(), 255); // the white colour part
    }

    void ddsUncompressedAndTenBitHeader()
    {
        QString error;
        // 2x1 BGRA with masks.
        QByteArray data = ddsHeader(2, 1, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
        data += QByteArray::fromHex("0000ff80" "ff000040"); // B G R A: red a=128, blue a=64
        const QImage image = ExtraFormats::readDds(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 0), QColor(255, 0, 0, 128));
        QCOMPARE(image.pixelColor(1, 0), QColor(0, 0, 255, 64));

        // A DX10 header around BC1 (DXGI format 71).
        data = ddsHeader(4, 4, 4, kDx10);
        data += QByteArray(20, '\0');
        put32(data, 128, 71);
        data += bc1Block(0x07E0, 0x0000, 0); // green
        const QImage dx10 = ExtraFormats::readDds(data, &error);
        QVERIFY2(!dx10.isNull(), qPrintable(error));
        QCOMPARE(dx10.pixelColor(2, 2), QColor(0, 255, 0));

        // A DX10 header around plain RGBA (format 28) and BGRA (format 87).
        data = ddsHeader(2, 1, 4, kDx10) + QByteArray(20, '\0');
        put32(data, 128, 28);
        data += QByteArray::fromHex("ff000080" "0000ff40"); // R G B A
        const QImage rgba = ExtraFormats::readDds(data, &error);
        QVERIFY2(!rgba.isNull(), qPrintable(error));
        QCOMPARE(rgba.pixelColor(0, 0), QColor(255, 0, 0, 128));
        QCOMPARE(rgba.pixelColor(1, 0), QColor(0, 0, 255, 64));
        put32(data, 128, 87);
        const QImage bgra = ExtraFormats::readDds(data, &error);
        QVERIFY2(!bgra.isNull(), qPrintable(error));
        QCOMPARE(bgra.pixelColor(0, 0), QColor(0, 0, 255, 128));
    }

    void ddsRejectsDamagedFiles()
    {
        QString error;
        QVERIFY(ExtraFormats::readDds("not a dds file at all", &error).isNull());
        QVERIFY(!error.isEmpty());
        QByteArray data = ddsHeader(64, 64, 4, kDxt1); // promises much more data than there is
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY(error.contains("cut short"));
        data = ddsHeader(100000, 100000, 4, kDxt1);
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY(error.contains("size"));
        data = ddsHeader(4, 4, 4, 0x12345678);
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY(error.contains("not supported"));
    }

    void ddsRefusesHugeClaimsWithLittleData()
    {
        // Each path claims 16384 x 16384, a legal size, with only a few bytes behind it.
        QString error;
        QByteArray data = ddsHeader(16384, 16384, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
        data += QByteArray(16, '\0');
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));

        data = ddsHeader(16384, 16384, 4, kDx10) + QByteArray(20, '\0');
        put32(data, 128, 28);
        data += QByteArray(16, '\0');
        error.clear();
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));

        data = ddsHeader(16384, 16384, 4, kDxt5) + QByteArray(16, '\0');
        error.clear();
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));

        // The DX10 extension itself is missing.
        data = ddsHeader(4, 4, 4, kDx10) + QByteArray(10, '\0');
        error.clear();
        QVERIFY(ExtraFormats::readDds(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));
    }

    // ------------------------------------------------------------ HDR

    void radianceHdrIsToneMapped()
    {
        QString error;
        // 2 x 2, flat: white-ish (1.0), black, flipped layout "+Y".
        QByteArray data = hdrHeader("-Y 2 +X 2");
        data += QByteArray::fromHex("80808081" "00000000" "00000000" "80808081");
        // 0x80 * 2^(0x81 - 136) = 128 * 2^-7 = 1.0
        QImage image = ExtraFormats::readRadianceHdr(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(2, 2));
        const QColor bright = image.pixelColor(0, 0);
        QVERIFY(bright.red() > 150 && bright.red() < 230); // 1.0 maps to about 186
        QCOMPARE(bright.red(), bright.green());
        QCOMPARE(image.pixelColor(1, 0), QColor(0, 0, 0));
        QCOMPARE(image.pixelColor(1, 1).red(), bright.red());

        // "+Y" means the first row in the file is the bottom row.
        data = hdrHeader("+Y 2 +X 1") + QByteArray::fromHex("80808081" "00000000");
        image = ExtraFormats::readRadianceHdr(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 1).red(), bright.red());
        QCOMPARE(image.pixelColor(0, 0), QColor(0, 0, 0));
    }

    void radianceHdrRunLengthRows()
    {
        QString error;
        // Width 16 uses the run-length form: 2, 2, width, then four coded planes.
        QByteArray data = hdrHeader("-Y 1 +X 16");
        data += QByteArray::fromHex("0202" "0010");
        for (int channel = 0; channel < 4; ++channel) {
            data.append(char(128 + 16)); // a run of 16 equal bytes
            data.append(char(channel == 3 ? 129 : 128));
        }
        const QImage image = ExtraFormats::readRadianceHdr(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(16, 1));
        QCOMPARE(image.pixelColor(0, 0), image.pixelColor(15, 0));
        QVERIFY(image.pixelColor(7, 0).red() > 150);
        // A run that does not fit the row is damage.
        data = hdrHeader("-Y 1 +X 16") + QByteArray::fromHex("0202" "0010") + QByteArray(1, char(128 + 100)) + "x";
        QVERIFY(ExtraFormats::readRadianceHdr(data, &error).isNull());
        QVERIFY(ExtraFormats::readRadianceHdr("#?RADIANCE\nFORMAT=32-bit_rle_xyze\n\n-Y 1 +X 1\n....", &error).isNull());
        QVERIFY(ExtraFormats::readRadianceHdr("plain text", &error).isNull());
        // A few bytes claiming 300 megapixels are refused before anything is allocated.
        data = hdrHeader("-Y 30000 +X 10000") + QByteArray::fromHex("0202" "2710") + QByteArray(8, char(255));
        QVERIFY(ExtraFormats::readRadianceHdr(data, &error).isNull());
        QVERIFY(error.contains("cut short"));
    }

    void radianceHdrSizeCheckKeepsTheSmallestValidFiles()
    {
        QString error;
        // Width 128 coded in the fewest bytes possible: per channel a run of 127, then of 1.
        QByteArray data = hdrHeader("-Y 1 +X 128") + QByteArray::fromHex("0202" "0080");
        for (int channel = 0; channel < 4; ++channel) {
            const char value = char(channel == 3 ? 129 : 128);
            data.append(char(128 + 127));
            data.append(value);
            data.append(char(128 + 1));
            data.append(value);
        }
        QImage image = ExtraFormats::readRadianceHdr(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(128, 1));
        QCOMPARE(image.pixelColor(127, 0), image.pixelColor(0, 0));
        QVERIFY(image.pixelColor(127, 0).red() > 150);
        // One byte less is cut short.
        data.chop(1);
        QVERIFY(ExtraFormats::readRadianceHdr(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));

        // A width that could be run-length coded, stored flat instead.
        data = hdrHeader("-Y 2 +X 8") + QByteArray(64, char(128));
        image = ExtraFormats::readRadianceHdr(data, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(8, 2));

        // Flat rows four bytes short.
        data = hdrHeader("-Y 4 +X 4") + QByteArray(60, char(128));
        error.clear();
        QVERIFY(ExtraFormats::readRadianceHdr(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));
    }

    // ------------------------------------------------------------ Photoshop

    void photoshopRawAndRunLengthAgree()
    {
        QString error;
        const QByteArray red(4, char(200)), green(4, char(100)), blue(4, char(50));
        const QImage raw = ExtraFormats::readPsd(psd(2, 2, 3, 8, {red, green, blue}), &error);
        QVERIFY2(!raw.isNull(), qPrintable(error));
        QCOMPARE(raw.size(), QSize(2, 2));
        QCOMPARE(raw.pixelColor(1, 1), QColor(200, 100, 50));
        const QImage coded = ExtraFormats::readPsd(psd(2, 2, 3, 8, {red, green, blue}, true), &error);
        QVERIFY2(!coded.isNull(), qPrintable(error));
        QCOMPARE(coded, raw);
    }

    void photoshopAlphaGrayAndSixteenBits()
    {
        QString error;
        // RGB with a fourth channel is alpha.
        QImage image = ExtraFormats::readPsd(psd(1, 1, 3, 8, {QByteArray(1, char(10)), QByteArray(1, char(20)),
                                                             QByteArray(1, char(30)), QByteArray(1, char(128))}), &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 0), QColor(10, 20, 30, 128));
        // Grayscale.
        image = ExtraFormats::readPsd(psd(2, 1, 1, 8, {QByteArray("\x10\xF0", 2)}), &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 0), QColor(16, 16, 16));
        QCOMPARE(image.pixelColor(1, 0), QColor(240, 240, 240));
        // 16 bits per channel: the high bytes are used.
        image = ExtraFormats::readPsd(psd(1, 1, 3, 16, {QByteArray("\x80\x00", 2), QByteArray("\xFF\xFF", 2),
                                                       QByteArray("\x00\x10", 2)}), &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(0, 0), QColor(128, 255, 0));
    }

    void photoshopRefusesWhatItCannotShow()
    {
        QString error;
        QVERIFY(ExtraFormats::readPsd(psd(1, 1, 4, 8, {QByteArray(1, 'a'), QByteArray(1, 'b'), QByteArray(1, 'c'),
                                                       QByteArray(1, 'd')}), &error).isNull()); // CMYK
        QVERIFY(error.contains("color mode"));
        QVERIFY(ExtraFormats::readPsd(psd(1, 1, 3, 32, {QByteArray(4, 'a'), QByteArray(4, 'b'), QByteArray(4, 'c')}),
                                      &error).isNull());
        QByteArray truncated = psd(4, 4, 3, 8, {QByteArray(16, 'a'), QByteArray(16, 'b'), QByteArray(16, 'c')});
        truncated.truncate(truncated.size() - 20);
        QVERIFY(ExtraFormats::readPsd(truncated, &error).isNull());
        QVERIFY(error.contains("cut short"));
        QByteArray big = psd(1, 1, 3, 8, {QByteArray(1, 'a'), QByteArray(1, 'b'), QByteArray(1, 'c')});
        big[5] = 2; // version 2: a large document
        QVERIFY(ExtraFormats::readPsd(big, &error).isNull());
        QVERIFY(ExtraFormats::readPsd("8BPS", &error).isNull());
    }

    void photoshopRunLengthRowsAreCheckedFirst()
    {
        QString error;
        // 300 pixels a row, each row in the fewest bytes PackBits allows: still read.
        const QByteArray red = wideRun(char(200)), green = wideRun(char(100)), blue = wideRun(char(50));
        QImage image = ExtraFormats::readPsd(psdCoded(300, 1, {red, green, blue}), &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(300, 1));
        QCOMPARE(image.pixelColor(0, 0), QColor(200, 100, 50));
        QCOMPARE(image.pixelColor(299, 0), QColor(200, 100, 50));

        // Channels past color and alpha are skipped, so their rows may be anything.
        image = ExtraFormats::readPsd(psdCoded(300, 1, {red, green, blue, wideRun(char(128)), QByteArray()}), &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.pixelColor(150, 0), QColor(200, 100, 50, 128));

        // A color row too short to fill 300 pixels.
        error.clear();
        QVERIFY(ExtraFormats::readPsd(psdCoded(300, 1, {red, QByteArray("\x81\x64", 2), blue}), &error).isNull());
        QVERIFY2(error.contains("damaged"), qPrintable(error));

        // The row table claims more bytes than the file holds.
        QByteArray data = psdCoded(300, 1, {red, green, blue});
        data[40] = char(0xFF); // the first row length, just after the header and the compression
        data[41] = char(0xFF);
        error.clear();
        QVERIFY(ExtraFormats::readPsd(data, &error).isNull());
        QVERIFY2(error.contains("cut short"), qPrintable(error));
    }

    // ------------------------------------------------------------ RAW

    void rawFilesShowTheirPreviewUpright()
    {
#ifndef REVELIO_HAVE_EXIV2
        QSKIP("RAW previews need Exiv2");
#else
        QImage wide(60, 40, QImage::Format_RGB32);
        wide.fill(Qt::blue);
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 30; ++x)
                wide.setPixelColor(x, y, Qt::red); // top-left red
        QTemporaryDir dir;
        const QString upright = dir.filePath("a.dng");
        QVERIFY(write(upright, rawLikeFile(wide, 1)));
        QString error;
        QImage image = ExtraFormats::rawPreview(upright, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(60, 40));
        QVERIFY(image.pixelColor(5, 5).red() > 200);

        // Orientation 6: the camera was turned; the preview is turned back.
        const QString turned = dir.filePath("b.cr2");
        QVERIFY(write(turned, rawLikeFile(wide, 6)));
        image = ExtraFormats::rawPreview(turned, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(40, 60));
        QVERIFY(image.pixelColor(35, 5).red() > 200); // the red corner moved to the top right

        QVERIFY(ExtraFormats::rawPreview(dir.filePath("none.nef"), &error).isNull());
        QVERIFY(write(dir.filePath("junk.arw"), "this is not a raw file"));
        QVERIFY(ExtraFormats::rawPreview(dir.filePath("junk.arw"), &error).isNull());
        QVERIFY(!error.isEmpty());
#endif
    }

    // ------------------------------------------------------------ dispatch

    void suffixesAreKnownAndQtOnesAreLeftToQt()
    {
        QVERIFY(ExtraFormats::isExtra("x.dds"));
        QVERIFY(ExtraFormats::isExtra("x.HDR"));
        QVERIFY(ExtraFormats::isExtra("x.psd"));
        QVERIFY(!ExtraFormats::isExtra("x.png"));
        QVERIFY(!ExtraFormats::isExtra("x.jpg"));
        QVERIFY(!ExtraFormats::isExtra("x.txt"));
        QVERIFY(ExtraFormats::suffixes().contains("dds"));
        QVERIFY(ExtraFormats::describe().contains("dds"));
#ifdef REVELIO_HAVE_EXIV2
        QVERIFY(ExtraFormats::isExtra("x.dng"));
        QVERIFY(ExtraFormats::isExtra("x.nef"));
#endif
        QVERIFY(Playlist::isSupported("holiday.dds"));
        QVERIFY(!Playlist::isSupported("holiday.xyz"));
    }

    void theLoaderBrowsesFiltersAndConvertsThem()
    {
        QTemporaryDir dir;
        QString error;
        QByteArray dds = ddsHeader(8, 4, 4, kDxt1);
        dds += bc1Block(0xF800, 0xF800, 0) + bc1Block(0x001F, 0x001F, 0);
        QVERIFY(write(dir.filePath("tex.dds"), dds));
        QByteArray hdr = hdrHeader("-Y 16 +X 32");
        for (int i = 0; i < 16 * 32; ++i)
            hdr += QByteArray::fromHex("80808081");
        QVERIFY(write(dir.filePath("sky.hdr"), hdr));
        QVERIFY(QImage(10, 10, QImage::Format_RGB32).save(dir.filePath("plain.png")));

        // The folder shows them next to Qt's own formats.
        const QStringList files = Playlist::scanDirectory(dir.path(), SortKey::Name, false);
        QCOMPARE(files.size(), 3);

        // The loader delivers them like any other image, reduced when asked.
        LoadResult result = ImageLoader::decode(dir.filePath("tex.dds"), QSize(), 0, true);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.fullSize, QSize(8, 4));
        QCOMPARE(result.image.size(), QSize(8, 4));
        bool dimensions = false;
        for (const auto &row : result.metadata)
            dimensions |= row.first == QLatin1String("Dimensions") && row.second.contains("8 × 4");
        QVERIFY(dimensions);
        result = ImageLoader::decode(dir.filePath("sky.hdr"), QSize(8, 8), 0, false);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.fullSize, QSize(32, 16)); // what the file holds
        QCOMPARE(result.image.size(), QSize(8, 4)); // what is held in memory
        QVERIFY(result.isReduced());

        // Damaged: an error, not a crash.
        QVERIFY(write(dir.filePath("bad.dds"), "DDS short"));
        result = ImageLoader::decode(dir.filePath("bad.dds"));
        QVERIFY(!result.error.isEmpty());
        QVERIFY(result.image.isNull());

        // Sizes for sorting and filtering.
        QCOMPARE(ExtraFormats::pictureSize(dir.filePath("tex.dds")), QSize(8, 4));
        QCOMPARE(ExtraFormats::pictureSize(dir.filePath("plain.png")), QSize(10, 10));
        ImageFilter filter;
        filter.minWidth = 20;
        QCOMPARE(filterFiles(files, filter).size(), 1); // only the HDR picture
        QStringList bySize = files;
        Playlist::sort(bySize, SortKey::Dimensions, false);
        QVERIFY(bySize.first().endsWith("tex.dds")); // 32 pixels; the PNG has 100, the HDR picture 512
        QVERIFY(bySize.last().endsWith("sky.hdr"));

        // Copies in another format.
        QTemporaryDir out;
        Batch::ConvertOptions options;
        options.format = "png";
        options.folder = out.path();
        options.longSide = 16;
        QString written;
        QCOMPARE(Batch::convert(dir.filePath("sky.hdr"), options, &written), QString());
        QCOMPARE(QImage(written).size(), QSize(16, 8));
        QVERIFY(!Batch::convert(dir.filePath("bad.dds"), options).isEmpty());

        // The similar-image search can read them too.
        QImage detail(64, 64, QImage::Format_RGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                detail.setPixel(x, y, qRgb((x * 4) & 255, (y * 4) & 255, 128));
        QVERIFY(ExtraFormats::loadAny(dir.filePath("tex.dds"), 256).width() == 8);
        QVERIFY(ExtraFormats::loadAny(dir.filePath("plain.png"), 4).width() == 4);
    }

    // ------------------------------------------------------------ damaged input

    void damagedFilesOfTheNewFormatsNeverCrash()
    {
        QTemporaryDir dir;
        QByteArray dds = ddsHeader(16, 16, 4, kDxt5);
        for (int i = 0; i < 16; ++i)
            dds += QByteArray(8, char(0x77 + i)) + bc1Block(0xF81F, 0x07E0, 0x1B1B1B1B);
        QByteArray hdr = hdrHeader("-Y 8 +X 16");
        hdr += QByteArray::fromHex("0202" "0010");
        for (int channel = 0; channel < 4; ++channel)
            hdr += QByteArray(1, char(128 + 16)) + QByteArray(1, char(100 + channel));
        QByteArray psdFile = psd(8, 8, 3, 8, {QByteArray(64, 'a'), QByteArray(64, 'b'), QByteArray(64, 'c')}, true);
        QImage preview(32, 24, QImage::Format_RGB32);
        preview.fill(Qt::green);
        const QList<QPair<QString, QByteArray>> sources{
            {"dds", dds}, {"hdr", hdr}, {"psd", psdFile}, {"dng", rawLikeFile(preview, 6)}};

        QRandomGenerator random(777);
        int variants = 0;
        for (const auto &[suffix, original] : sources) {
            for (int i = 0; i < 150; ++i, ++variants) {
                QByteArray data = original;
                if (i % 3 == 0) {
                    data.truncate(int(random.bounded(quint32(data.size()))));
                } else {
                    for (int flips = 1 + int(random.bounded(10u)); flips > 0; --flips)
                        data[int(random.bounded(quint32(data.size())))] = char(random.bounded(256u));
                }
                const QString file = dir.filePath(QStringLiteral("v%1.%2").arg(variants).arg(suffix));
                QVERIFY(write(file, data));
                const LoadResult result = ImageLoader::decode(file, QSize(100, 100), 0, true);
                QVERIFY2(!result.image.isNull() || !result.error.isEmpty(), qPrintable(file));
                if (!result.image.isNull()) {
                    QVERIFY(result.image.width() > 0 && result.image.height() > 0);
                    QVERIFY(result.image.width() <= 100 && result.image.height() <= 100);
                }
            }
        }
        QVERIFY(variants >= 600);
    }

    // ------------------------------------------------------------ the system's codecs

    void theSystemReadsWhatItCanWrite()
    {
#ifdef Q_OS_MACOS
        // ImageIO writes some of the formats it reads; read each back through Revelio.
        struct Case { const char *uti; const char *suffix; };
        const Case cases[] = {{"public.avif", "avif"}, {"com.ilm.openexr-image", "exr"},
                              {"public.jpeg-2000", "jp2"}, {"com.adobe.photoshop-image", "psd"}};
        QImage source(48, 32, QImage::Format_RGB32);
        source.fill(QColor(220, 40, 160));
        CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef context = CGBitmapContextCreate(source.bits(), 48, 32, 8, size_t(source.bytesPerLine()), colors,
                                                     kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst);
        CGImageRef cg = CGBitmapContextCreateImage(context);
        CGContextRelease(context);
        CGColorSpaceRelease(colors);
        auto release = qScopeGuard([cg] { CGImageRelease(cg); });
        QTemporaryDir dir;
        int tried = 0;
        for (const Case &c : cases) {
            if (!ExtraFormats::systemSuffixes().contains(QLatin1String(c.suffix)))
                continue;
            const QByteArray path = QFile::encodeName(dir.filePath(QStringLiteral("s.") + QLatin1String(c.suffix)));
            CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()),
                                                                   path.size(), false);
            CFStringRef type = CFStringCreateWithCString(nullptr, c.uti, kCFStringEncodingUTF8);
            CGImageDestinationRef destination = CGImageDestinationCreateWithURL(url, type, 1, nullptr);
            CFRelease(url);
            CFRelease(type);
            if (!destination)
                continue; // this system cannot write it; reading was checked elsewhere
            CGImageDestinationAddImage(destination, cg, nullptr);
            const bool wrote = CGImageDestinationFinalize(destination);
            CFRelease(destination);
            if (!wrote || QFileInfo(QString::fromUtf8(path)).size() == 0)
                continue; // some writers claim success and leave an empty file
            ++tried;
            QSize full;
            QString error;
            const QImage image = ExtraFormats::read(QString::fromUtf8(path), QSize(), &full, &error);
            QVERIFY2(!image.isNull(), qPrintable(QString(c.suffix) + ": " + error));
            QCOMPARE(full, QSize(48, 32));
            const QColor pixel = image.pixelColor(20, 10);
            // Lossy codecs and floating point formats drift a little.
            QVERIFY2(qAbs(pixel.red() - 220) < 40 && qAbs(pixel.green() - 40) < 40 && qAbs(pixel.blue() - 160) < 40,
                     qPrintable(QStringLiteral("%1: %2").arg(c.suffix, pixel.name())));
            // Reduced while decoding.
            const QImage small = ExtraFormats::read(QString::fromUtf8(path), QSize(24, 24), &full, &error);
            QVERIFY(!small.isNull());
            QVERIFY(small.width() <= 24 && small.height() <= 24);
            QCOMPARE(full, QSize(48, 32));
            // And through the loader.
            const LoadResult result = ImageLoader::decode(QString::fromUtf8(path), QSize(), 0, false);
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        }
        if (tried == 0)
            QSKIP("This system cannot write any of the test formats");
        // Reading what is not an image fails cleanly.
        QVERIFY(write(dir.filePath("broken.avif"), "not an avif file"));
        QSize full;
        QString error;
        QVERIFY(ExtraFormats::read(dir.filePath("broken.avif"), QSize(), &full, &error).isNull());
        QVERIFY(!error.isEmpty());
        // The system lists what it knows.
        QVERIFY(ExtraFormats::systemSuffixes().contains("avif"));
        QVERIFY(ExtraFormats::systemSuffixes().contains("jxl"));
        QVERIFY(ExtraFormats::systemSuffixes().contains("dng"));
#else
        QSKIP("The system codec test runs on macOS");
#endif
    }

    // A 16-bit picture reduced for the screen is held at 8 bits a channel; at full size,
    // which is what edits are saved from, it keeps its depth. Either way the Information
    // panel describes the file.
    void reducedSixteenBitIsHeldAtEightBits()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("deep.png");
        QImage deep(400, 300, QImage::Format_RGBA64);
        deep.fill(QColor::fromRgba64(40000, 20000, 10000, 65535));
        QVERIFY(deep.save(path));
        const auto row = [](const LoadResult &result, const QString &label) {
            for (const auto &[key, value] : readMetadata(result)) {
                if (key == label)
                    return value;
            }
            return QString();
        };

        const LoadResult reduced = ImageLoader::decode(path, QSize(100, 100), 0, false);
        QVERIFY(reduced.isReduced());
        QVERIFY2(reduced.image.depth() == 32, qPrintable(QString::number(reduced.image.format())));
        QCOMPARE(row(reduced, "Bits per pixel"), QStringLiteral("64"));
        QCOMPARE(row(reduced, "Channels"), QStringLiteral("4"));

        const LoadResult full = ImageLoader::decode(path, QSize(), 0, false);
        QCOMPARE(full.image.depth(), 64);
        QCOMPARE(row(full, "Bits per pixel"), QStringLiteral("64"));
    }

    // The system scales to a longest side; that side must come from the bound's shape.
    void theSystemStaysWithinTheBound()
    {
#ifdef Q_OS_MACOS
        QTemporaryDir dir;
        const QString path = dir.filePath("wide.png");
        QImage source(300, 200, QImage::Format_RGB32);
        source.fill(Qt::darkCyan);
        QVERIFY(source.save(path));
        QSize full;
        QString error;
        const QImage image = ExtraFormats::readWithSystem(path, QSize(160, 80), &full, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(full, QSize(300, 200));
        QVERIFY2(image.width() <= 160 && image.height() <= 80,
                 qPrintable(QStringLiteral("%1x%2").arg(image.width()).arg(image.height())));
        QVERIFY(image.height() >= 79); // and no smaller than that
#else
        QSKIP("The system codec test runs on macOS");
#endif
    }

    // An AVIF turned a quarter counter-clockwise (irot) and mirrored top to bottom (imir):
    // the red left half of the sample ends up at the top.
    void avifRotationAndMirrorAreApplied()
    {
        const QString file = QStringLiteral(TEST_DATA_DIR "/rotated.avif");
        if (!ExtraFormats::systemSuffixes().contains("avif") && !ExtraFormats::librarySuffixes().contains("avif"))
            QSKIP("No AVIF codec in this build");
        QSize full;
        QString error;
        const QImage image = ExtraFormats::read(file, QSize(), &full, &error);
        if (image.isNull() && error.contains(QLatin1String("no codec")))
            QSKIP("The system has no AVIF codec installed");
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.size(), QSize(24, 32));
        QCOMPARE(full, QSize(24, 32));
        const QColor top = image.pixelColor(12, 4), bottom = image.pixelColor(12, 28);
        QVERIFY2(top.red() > 150 && top.blue() < 100, qPrintable("top " + top.name()));
        QVERIFY2(bottom.blue() > 150 && bottom.red() < 100, qPrintable("bottom " + bottom.name()));
    }

    // ------------------------------------------------------------ libraries

    // Small pictures of a red left half and a blue right half, in formats that need a codec
    // from the system or a library: read wherever this build has one.
    void samplePicturesAreReadWhereACodecExists()
    {
        int tried = 0;
        for (const QString &suffix : {QStringLiteral("avif"), QStringLiteral("exr"), QStringLiteral("jxl")}) {
            const QString file = QStringLiteral(TEST_DATA_DIR "/sample.") + suffix;
            if (!QFileInfo::exists(file) || !ExtraFormats::suffixes().contains(suffix))
                continue;
            if (ExtraFormats::systemSuffixes().contains(suffix) == false && ExtraFormats::librarySuffixes().contains(suffix) == false)
                continue;
            ++tried;
            QSize full;
            QString error;
            const QImage image = ExtraFormats::read(file, QSize(), &full, &error);
            if (image.isNull() && error.contains(QLatin1String("no codec"))) {
                --tried; // the system has no codec installed for it (Windows)
                continue;
            }
            QVERIFY2(!image.isNull(), qPrintable(suffix + ": " + error));
            QCOMPARE(full, QSize(32, 24));
            const QColor left = image.pixelColor(4, 12), right = image.pixelColor(28, 12);
            QVERIFY2(left.red() > 150 && left.blue() < 100, qPrintable(suffix + " left " + left.name()));
            QVERIFY2(right.blue() > 150 && right.red() < 100, qPrintable(suffix + " right " + right.name()));
            // The loader shows them, reduced if asked.
            const LoadResult result = ImageLoader::decode(file, QSize(16, 16), 0, true);
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
            QCOMPARE(result.fullSize, QSize(32, 24));
            QVERIFY(result.image.width() <= 16);

            // Damaged copies fail cleanly, and never crash or hang.
            QFile source(file);
            QVERIFY(source.open(QIODevice::ReadOnly));
            const QByteArray data = source.readAll();
            QTemporaryDir dir;
            QRandomGenerator random(99);
            for (int i = 0; i < 80; ++i) {
                QByteArray copy = data;
                if (i % 2)
                    copy.truncate(int(random.bounded(quint32(copy.size()))));
                else
                    copy[int(random.bounded(quint32(copy.size())))] = char(random.bounded(256u));
                const QString damaged = dir.filePath(QStringLiteral("d%1.%2").arg(i).arg(suffix));
                QVERIFY(write(damaged, copy));
                QString problem;
                (void)ExtraFormats::read(damaged, QSize(), nullptr, &problem);
            }
        }
        if (tried == 0)
            QSKIP("No AVIF, JPEG XL or OpenEXR codec in this build");
    }
};

QTEST_MAIN(FormatTest)
#include "tst_formats.moc"
