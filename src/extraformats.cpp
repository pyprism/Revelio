// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "extraformats.h"

#include "filefacts.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>
#include <QTransform>

#include <cmath>
#include <cstring>

#ifdef REVELIO_HAVE_EXIV2
#include <exiv2/exiv2.hpp>
#endif

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ExtraFormats", text);
}

// Upper bounds, so that a damaged or hostile header cannot ask for gigabytes.
constexpr int kMaximumSide = 32768;
constexpr qint64 kMaximumPixels = 300LL * 1000 * 1000;
constexpr qint64 kMaximumFile = 1024LL * 1024 * 1024;

bool sizeAllowed(qint64 width, qint64 height)
{
    return width > 0 && height > 0 && width <= kMaximumSide && height <= kMaximumSide
           && width * height <= kMaximumPixels;
}

quint32 le32(const uchar *p) { return quint32(p[0]) | quint32(p[1]) << 8 | quint32(p[2]) << 16 | quint32(p[3]) << 24; }
quint16 le16(const uchar *p) { return quint16(p[0] | p[1] << 8); }
quint32 be32(const uchar *p) { return quint32(p[0]) << 24 | quint32(p[1]) << 16 | quint32(p[2]) << 8 | quint32(p[3]); }
quint16 be16(const uchar *p) { return quint16(p[0] << 8 | p[1]); }

const QStringList &rawSuffixes()
{
    static const QStringList list{"cr2", "crw", "nef", "nrw", "arw", "srf", "sr2", "raf", "orf", "rw2",
                                  "rwl", "pef", "dng", "erf", "mrw", "kdc", "dcr", "3fr", "mef", "mos",
                                  "raw", "srw", "x3f", "iiq", "gpr", "cr3"};
    return list;
}

QStringList portableSuffixes()
{
    QStringList list{"dds", "hdr", "psd"};
#ifdef REVELIO_HAVE_EXIV2
    list += rawSuffixes();
#endif
    return list;
}

QSet<QString> allSuffixes()
{
    QSet<QString> set;
    for (const QStringList &list : {portableSuffixes(), ExtraFormats::systemSuffixes(),
                                    ExtraFormats::librarySuffixes()}) {
        for (const QString &suffix : list)
            set.insert(suffix);
    }
    return set;
}

QByteArray readFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return {};
    }
    if (file.size() > kMaximumFile) {
        *error = tr("The file is too large.");
        return {};
    }
    return file.readAll();
}

// --- DDS -------------------------------------------------------------------

struct Rgba { quint8 r, g, b, a; };

Rgba from565(quint16 c)
{
    const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return {quint8(r << 3 | r >> 2), quint8(g << 2 | g >> 4), quint8(b << 3 | b >> 2), 255};
}

// Four colors of a BC1 block (colour part of BC1, BC2 and BC3).
void colorBlock(const uchar *block, Rgba colors[4], bool allowAlpha)
{
    const quint16 c0 = le16(block), c1 = le16(block + 2);
    colors[0] = from565(c0);
    colors[1] = from565(c1);
    if (c0 > c1 || !allowAlpha) {
        for (int i = 0; i < 3; ++i) {
            const quint8 a = (&colors[0].r)[i], b = (&colors[1].r)[i];
            (&colors[2].r)[i] = quint8((2 * a + b) / 3);
            (&colors[3].r)[i] = quint8((a + 2 * b) / 3);
        }
        colors[2].a = colors[3].a = 255;
    } else {
        for (int i = 0; i < 3; ++i)
            (&colors[2].r)[i] = quint8(((&colors[0].r)[i] + (&colors[1].r)[i]) / 2);
        colors[2].a = 255;
        colors[3] = {0, 0, 0, 0};
    }
}

// One channel of BC3 alpha or BC4/BC5: eight values from two end points.
void channelBlock(const uchar *block, quint8 values[16])
{
    quint8 table[8];
    table[0] = block[0];
    table[1] = block[1];
    if (table[0] > table[1]) {
        for (int i = 1; i < 7; ++i)
            table[i + 1] = quint8(((7 - i) * table[0] + i * table[1]) / 7);
    } else {
        for (int i = 1; i < 5; ++i)
            table[i + 1] = quint8(((5 - i) * table[0] + i * table[1]) / 5);
        table[6] = 0;
        table[7] = 255;
    }
    quint64 bits = 0;
    for (int i = 0; i < 6; ++i)
        bits |= quint64(block[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i)
        values[i] = table[(bits >> (3 * i)) & 7];
}

int shiftOf(quint32 mask)
{
    int shift = 0;
    while (mask && !(mask & 1)) {
        mask >>= 1;
        ++shift;
    }
    return shift;
}

quint8 scaleTo8(quint32 value, quint32 mask)
{
    if (!mask)
        return 0;
    const int shift = shiftOf(mask);
    const quint32 max = mask >> shift;
    return quint8((((value & mask) >> shift) * 255 + max / 2) / max);
}

} // namespace

QImage ExtraFormats::readDds(const QByteArray &data, QString *error)
{
    const uchar *p = reinterpret_cast<const uchar *>(data.constData());
    const qint64 size = data.size();
    if (size < 128 || std::memcmp(p, "DDS ", 4) != 0) {
        *error = tr("Not a DDS file.");
        return {};
    }
    const quint32 height = le32(p + 12), width = le32(p + 16);
    if (!sizeAllowed(width, height)) {
        *error = tr("The picture has an unsupported size.");
        return {};
    }
    const quint32 pixelFlags = le32(p + 80);
    const quint32 fourCC = le32(p + 84);
    const quint32 bits = le32(p + 88);
    const quint32 maskR = le32(p + 92), maskG = le32(p + 96), maskB = le32(p + 100), maskA = le32(p + 104);
    qint64 offset = 128;

    enum { Rgb, Bc1, Bc2, Bc3, Bc4, Bc5 } kind = Rgb;
    constexpr quint32 kDxt1 = 0x31545844, kDxt3 = 0x33545844, kDxt5 = 0x35545844;
    constexpr quint32 kAti1 = 0x31495441, kAti2 = 0x32495441, kBc4u = 0x55344342, kBc5u = 0x55354342;
    constexpr quint32 kDx10 = 0x30315844;
    if (pixelFlags & 4) { // a four-character code
        quint32 code = fourCC;
        if (code == kDx10) {
            if (size < 148) {
                *error = tr("The file is cut short.");
                return {};
            }
            const quint32 format = le32(p + 128);
            offset = 148;
            switch (format) {
            case 70: case 71: case 72: code = kDxt1; break;
            case 73: case 74: case 75: code = kDxt3; break;
            case 76: case 77: case 78: code = kDxt5; break;
            case 79: case 80: code = kAti1; break;
            case 82: case 83: code = kAti2; break;
            case 28: case 29: case 87: case 91: kind = Rgb; code = 0; break; // 8-bit RGBA / BGRA
            default:
                *error = tr("This DDS pixel format is not supported.");
                return {};
            }
            if (code == 0) {
                // R8G8B8A8 or B8G8R8A8 with no mask in the header
                if (size - offset < qint64(width) * height * 4) {
                    *error = tr("The file is cut short.");
                    return {};
                }
                QImage image(int(width), int(height), QImage::Format_RGBA8888);
                if (image.isNull()) {
                    *error = tr("Not enough memory for the picture.");
                    return {};
                }
                for (quint32 y = 0; y < height; ++y)
                    std::memcpy(image.scanLine(int(y)), p + offset + qint64(y) * width * 4, width * 4);
                if (format == 87 || format == 91)
                    image = image.rgbSwapped();
                return image;
            }
        }
        switch (code) {
        case kDxt1: kind = Bc1; break;
        case kDxt3: kind = Bc2; break;
        case kDxt5: kind = Bc3; break;
        case kAti1: case kBc4u: kind = Bc4; break;
        case kAti2: case kBc5u: kind = Bc5; break;
        default:
            *error = tr("This DDS pixel format is not supported.");
            return {};
        }
    }

    // The picture is allocated only once the file is known to hold its data.
    QImage image;
    if (kind == Rgb) {
        if (!(pixelFlags & 0x40) && !(pixelFlags & 0x2)) { // neither RGB nor luminance
            *error = tr("This DDS pixel format is not supported.");
            return {};
        }
        const int bytes = int(bits / 8);
        if (bytes < 1 || bytes > 4 || bits % 8 != 0) {
            *error = tr("This DDS pixel format is not supported.");
            return {};
        }
        if (size - offset < qint64(width) * height * bytes) {
            *error = tr("The file is cut short.");
            return {};
        }
        image = QImage(int(width), int(height), QImage::Format_RGBA8888);
        if (image.isNull()) {
            *error = tr("Not enough memory for the picture.");
            return {};
        }
        const bool luminance = (pixelFlags & 0x20000) != 0;
        for (quint32 y = 0; y < height; ++y) {
            const uchar *row = p + offset + qint64(y) * width * bytes;
            uchar *out = image.scanLine(int(y));
            for (quint32 x = 0; x < width; ++x, out += 4) {
                quint32 v = 0;
                for (int i = 0; i < bytes; ++i)
                    v |= quint32(row[x * bytes + i]) << (8 * i);
                if (luminance) {
                    const quint8 l = scaleTo8(v, maskR);
                    out[0] = out[1] = out[2] = l;
                    out[3] = (pixelFlags & 1) ? scaleTo8(v, maskA) : 255;
                } else {
                    out[0] = scaleTo8(v, maskR);
                    out[1] = scaleTo8(v, maskG);
                    out[2] = scaleTo8(v, maskB);
                    out[3] = (pixelFlags & 1) ? scaleTo8(v, maskA) : 255;
                }
            }
        }
        return image;
    }

    const int blockBytes = (kind == Bc1 || kind == Bc4) ? 8 : 16;
    const quint32 blocksX = (width + 3) / 4, blocksY = (height + 3) / 4;
    if (size - offset < qint64(blocksX) * blocksY * blockBytes) {
        *error = tr("The file is cut short.");
        return {};
    }
    image = QImage(int(width), int(height), QImage::Format_RGBA8888);
    if (image.isNull()) {
        *error = tr("Not enough memory for the picture.");
        return {};
    }
    for (quint32 by = 0; by < blocksY; ++by) {
        for (quint32 bx = 0; bx < blocksX; ++bx) {
            const uchar *block = p + offset + (qint64(by) * blocksX + bx) * blockBytes;
            Rgba pixels[16];
            if (kind == Bc4 || kind == Bc5) {
                quint8 first[16], second[16];
                channelBlock(block, first);
                if (kind == Bc5)
                    channelBlock(block + 8, second);
                for (int i = 0; i < 16; ++i) {
                    pixels[i] = kind == Bc4 ? Rgba{first[i], first[i], first[i], 255}
                                            : Rgba{first[i], second[i], 128, 255};
                }
            } else {
                Rgba colors[4];
                const uchar *colorPart = kind == Bc1 ? block : block + 8;
                colorBlock(colorPart, colors, kind == Bc1);
                const quint32 indices = le32(colorPart + 4);
                quint8 alpha[16];
                if (kind == Bc2) {
                    for (int i = 0; i < 16; ++i) {
                        const int nibble = (block[i / 2] >> (4 * (i % 2))) & 15;
                        alpha[i] = quint8(nibble * 17);
                    }
                } else if (kind == Bc3) {
                    channelBlock(block, alpha);
                }
                for (int i = 0; i < 16; ++i) {
                    pixels[i] = colors[(indices >> (2 * i)) & 3];
                    if (kind == Bc2 || kind == Bc3)
                        pixels[i].a = alpha[i];
                }
            }
            for (int i = 0; i < 16; ++i) {
                const quint32 x = bx * 4 + i % 4, y = by * 4 + i / 4;
                if (x >= width || y >= height)
                    continue;
                uchar *out = image.scanLine(int(y)) + x * 4;
                out[0] = pixels[i].r;
                out[1] = pixels[i].g;
                out[2] = pixels[i].b;
                out[3] = pixels[i].a;
            }
        }
    }
    return image;
}

// --- Radiance HDR ----------------------------------------------------------

QImage ExtraFormats::readRadianceHdr(const QByteArray &data, QString *error)
{
    const uchar *p = reinterpret_cast<const uchar *>(data.constData());
    const qint64 size = data.size();
    if (size < 16 || (std::memcmp(p, "#?RADIANCE", 10) != 0 && std::memcmp(p, "#?RGBE", 6) != 0)) {
        *error = tr("Not a Radiance HDR file.");
        return {};
    }
    // Header lines until an empty line, then the resolution line.
    qint64 pos = 0;
    auto line = [&]() {
        const qint64 start = pos;
        while (pos < size && p[pos] != '\n')
            ++pos;
        const QByteArray text(reinterpret_cast<const char *>(p + start), int(pos - start));
        if (pos < size)
            ++pos;
        return text.trimmed();
    };
    bool rgbe = true;
    for (int i = 0; i < 64; ++i) {
        const QByteArray header = line();
        if (header.isEmpty())
            break;
        if (header.startsWith("FORMAT=") && header != "FORMAT=32-bit_rle_rgbe")
            rgbe = false;
    }
    if (!rgbe) {
        *error = tr("This HDR pixel format is not supported.");
        return {};
    }
    const QList<QByteArray> parts = line().split(' ');
    if (parts.size() != 4 || (parts[0] != "-Y" && parts[0] != "+Y") || (parts[2] != "+X" && parts[2] != "-X")) {
        *error = tr("The picture has an unsupported layout.");
        return {};
    }
    const int height = parts[1].toInt(), width = parts[3].toInt();
    if (!sizeAllowed(width, height)) {
        *error = tr("The picture has an unsupported size.");
        return {};
    }
    const bool flipY = parts[0] == "+Y", flipX = parts[2] == "-X";
    // The fewest bytes a row can take: flat, or run-length coded with runs of 127. A
    // few bytes claiming a huge picture are refused before anything is allocated.
    qint64 rowMinimum = qint64(width) * 4;
    if (width >= 8 && width < 32768)
        rowMinimum = qMin(rowMinimum, 4 + 4 * 2 * qint64((width + 126) / 127));
    if (size - pos < rowMinimum * height) {
        *error = tr("The file is cut short.");
        return {};
    }

    // Scanline by scanline into RGBE, then tone mapped.
    QByteArray rgbeLine(width * 4, 0);
    QImage image(width, height, QImage::Format_RGB32);
    if (image.isNull()) {
        *error = tr("Not enough memory for the picture.");
        return {};
    }
    auto toneMap = [](float v) {
        v = v / (1.0f + v); // Reinhard
        v = std::pow(qMax(0.0f, v), 1.0f / 2.2f);
        return quint8(qBound(0, int(v * 255.0f + 0.5f), 255));
    };
    for (int y = 0; y < height; ++y) {
        uchar *line_ = reinterpret_cast<uchar *>(rgbeLine.data());
        if (width >= 8 && width < 32768 && pos + 4 <= size && p[pos] == 2 && p[pos + 1] == 2
            && !(p[pos + 2] & 0x80)) {
            // New run-length form: four planes, each coded separately.
            if (((p[pos + 2] << 8) | p[pos + 3]) != width) {
                *error = tr("The picture data is damaged.");
                return {};
            }
            pos += 4;
            for (int channel = 0; channel < 4; ++channel) {
                int x = 0;
                while (x < width) {
                    if (pos >= size) {
                        *error = tr("The file is cut short.");
                        return {};
                    }
                    int count = p[pos++];
                    if (count > 128) {
                        count -= 128;
                        if (pos >= size || x + count > width) {
                            *error = tr("The picture data is damaged.");
                            return {};
                        }
                        const uchar value = p[pos++];
                        while (count--)
                            line_[(x++) * 4 + channel] = value;
                    } else {
                        if (count == 0 || pos + count > size || x + count > width) {
                            *error = tr("The picture data is damaged.");
                            return {};
                        }
                        while (count--)
                            line_[(x++) * 4 + channel] = p[pos++];
                    }
                }
            }
        } else {
            if (pos + qint64(width) * 4 > size) {
                *error = tr("The file is cut short.");
                return {};
            }
            std::memcpy(line_, p + pos, size_t(width) * 4);
            pos += qint64(width) * 4;
        }
        QRgb *out = reinterpret_cast<QRgb *>(image.scanLine(flipY ? height - 1 - y : y));
        for (int x = 0; x < width; ++x) {
            const uchar *c = line_ + x * 4;
            QRgb value = qRgb(0, 0, 0);
            if (c[3]) {
                const float scale = std::ldexp(1.0f, int(c[3]) - 136); // 2^(e-128) / 256
                value = qRgb(toneMap(c[0] * scale), toneMap(c[1] * scale), toneMap(c[2] * scale));
            }
            out[flipX ? width - 1 - x : x] = value;
        }
    }
    return image;
}

// --- Photoshop -------------------------------------------------------------

QImage ExtraFormats::readPsd(const QByteArray &data, QString *error)
{
    const uchar *p = reinterpret_cast<const uchar *>(data.constData());
    const qint64 size = data.size();
    if (size < 26 || std::memcmp(p, "8BPS", 4) != 0) {
        *error = tr("Not a Photoshop file.");
        return {};
    }
    const int version = be16(p + 4);
    const int channels = be16(p + 12);
    const quint32 height = be32(p + 14), width = be32(p + 18);
    const int depth = be16(p + 22), mode = be16(p + 24);
    if (version != 1) {
        *error = tr("Large Photoshop files (PSB) are not supported.");
        return {};
    }
    if (!sizeAllowed(width, height) || channels < 1 || channels > 56) {
        *error = tr("The picture has an unsupported size.");
        return {};
    }
    if (depth != 8 && depth != 16) {
        *error = tr("Only 8 and 16 bits per channel are supported.");
        return {};
    }
    // 1 = grayscale, 3 = RGB. (Bitmap, indexed, CMYK and Lab are not shown.)
    if (mode != 1 && mode != 3) {
        *error = tr("This Photoshop color mode is not supported.");
        return {};
    }
    qint64 pos = 26;
    for (int section = 0; section < 3; ++section) { // color data, resources, layers and masks
        if (pos + 4 > size) {
            *error = tr("The file is cut short.");
            return {};
        }
        pos += 4 + qint64(be32(p + pos));
    }
    if (pos + 2 > size) {
        *error = tr("The file is cut short.");
        return {};
    }
    const int compression = be16(p + pos);
    pos += 2;
    if (compression != 0 && compression != 1) {
        *error = tr("This Photoshop compression is not supported.");
        return {};
    }
    const int used = mode == 3 ? qMin(channels, 4) : qMin(channels, 2); // color, then alpha
    if (mode == 3 && channels < 3) {
        *error = tr("The picture data is damaged.");
        return {};
    }
    const int bytesPerSample = depth / 8;
    const qint64 planeBytes = qint64(width) * height * bytesPerSample;

    // Where each plane begins, in the (possibly RLE coded) data.
    QList<QByteArray> planes;
    if (compression == 0) {
        if (pos + planeBytes * channels > size) {
            *error = tr("The file is cut short.");
            return {};
        }
        for (int c = 0; c < used; ++c)
            planes << QByteArray(reinterpret_cast<const char *>(p + pos + planeBytes * c), int(planeBytes));
    } else {
        const qint64 table = pos;
        const qint64 rows = qint64(height) * channels;
        if (table + rows * 2 > size) {
            *error = tr("The file is cut short.");
            return {};
        }
        qint64 cursor = table + rows * 2;
        // Before memory is set aside for the planes: the rows must fit in the file, and
        // each row kept must be long enough to give a full row (two bytes per 128 at best).
        const qint64 rowBytes = qint64(width) * bytesPerSample;
        const qint64 rowMinimum = 2 * ((rowBytes + 127) / 128);
        qint64 total = 0;
        bool tooShort = false;
        for (int c = 0; c < channels; ++c) {
            for (quint32 y = 0; y < height; ++y) {
                const quint32 length = be16(p + table + (qint64(c) * height + y) * 2);
                tooShort |= c < used && length < rowMinimum;
                total += length;
            }
        }
        if (cursor + total > size) {
            *error = tr("The file is cut short.");
            return {};
        }
        if (tooShort) {
            *error = tr("The picture data is damaged.");
            return {};
        }
        for (int c = 0; c < channels; ++c) {
            QByteArray plane;
            const bool keep = c < used;
            if (keep)
                plane.reserve(int(planeBytes));
            for (quint32 y = 0; y < height; ++y) {
                const quint32 length = be16(p + table + (qint64(c) * height + y) * 2);
                if (cursor + length > size) {
                    *error = tr("The file is cut short.");
                    return {};
                }
                if (keep) {
                    qint64 produced = 0;
                    const uchar *in = p + cursor, *end = in + length;
                    while (in < end && produced < rowBytes) {
                        const int n = int(qint8(*in++));
                        if (n >= 0) {
                            const int count = n + 1;
                            if (in + count > end || produced + count > rowBytes)
                                break;
                            plane.append(reinterpret_cast<const char *>(in), count);
                            in += count;
                            produced += count;
                        } else if (n != -128) {
                            const int count = 1 - n;
                            if (in >= end || produced + count > rowBytes)
                                break;
                            plane.append(QByteArray(count, char(*in++)));
                            produced += count;
                        }
                    }
                    if (produced != rowBytes) {
                        *error = tr("The picture data is damaged.");
                        return {};
                    }
                }
                cursor += length;
            }
            if (keep)
                planes << plane;
        }
    }

    QImage image(int(width), int(height), QImage::Format_RGBA8888);
    if (image.isNull()) {
        *error = tr("Not enough memory for the picture.");
        return {};
    }
    auto sample = [&](int plane, qint64 index) -> quint8 {
        const uchar *q = reinterpret_cast<const uchar *>(planes[plane].constData()) + index * bytesPerSample;
        return depth == 8 ? q[0] : q[0]; // 16 bit: the high byte is enough
    };
    const bool alpha = (mode == 3 && used == 4) || (mode == 1 && used == 2);
    for (quint32 y = 0; y < height; ++y) {
        uchar *out = image.scanLine(int(y));
        for (quint32 x = 0; x < width; ++x, out += 4) {
            const qint64 i = qint64(y) * width + x;
            if (mode == 3) {
                out[0] = sample(0, i);
                out[1] = sample(1, i);
                out[2] = sample(2, i);
                out[3] = alpha ? sample(3, i) : 255;
            } else {
                out[0] = out[1] = out[2] = sample(0, i);
                out[3] = alpha ? sample(1, i) : 255;
            }
        }
    }
    return image;
}

// --- Camera RAW ------------------------------------------------------------

QImage ExtraFormats::rawPreview(const QString &path, QString *error)
{
#ifdef REVELIO_HAVE_EXIV2
    QString problem;
    const QByteArray bytes = readFile(path, &problem);
    if (bytes.isEmpty()) {
        *error = problem.isEmpty() ? tr("The file is empty.") : problem;
        return {};
    }
    try {
        auto file = Exiv2::ImageFactory::open(reinterpret_cast<const Exiv2::byte *>(bytes.constData()),
                                              size_t(bytes.size()));
        if (!file.get()) {
            *error = tr("This RAW file could not be opened.");
            return {};
        }
        file->readMetadata();
        Exiv2::PreviewManager manager(*file);
        const Exiv2::PreviewPropertiesList previews = manager.getPreviewProperties();
        const Exiv2::PreviewProperties *best = nullptr;
        for (const auto &properties : previews) {
            if (properties.extension_ != ".jpg" && properties.extension_ != ".tif")
                continue;
            if (!best || properties.width_ * properties.height_ > best->width_ * best->height_
                || (properties.width_ * properties.height_ == best->width_ * best->height_
                    && properties.size_ > best->size_))
                best = &properties;
        }
        if (!best) {
            *error = tr("This RAW file has no picture that can be shown.");
            return {};
        }
        const Exiv2::PreviewImage preview = manager.getPreviewImage(*best);
        QImage image = QImage::fromData(reinterpret_cast<const uchar *>(preview.pData()),
                                        int(preview.size()));
        if (image.isNull()) {
            *error = tr("The preview in this RAW file could not be read.");
            return {};
        }
        // The camera's orientation belongs to the file, not to the preview.
        int orientation = 1;
        const auto it = file->exifData().findKey(Exiv2::ExifKey("Exif.Image.Orientation"));
        if (it != file->exifData().end())
            orientation = QString::fromStdString(it->toString()).toInt(); // toLong/toInt64 differ between Exiv2 versions
        QTransform transform;
        switch (orientation) {
        case 2: transform.scale(-1, 1); break;
        case 3: transform.rotate(180); break;
        case 4: transform.scale(1, -1); break;
        case 5: transform.rotate(90); transform.scale(-1, 1); break;
        case 6: transform.rotate(90); break;
        case 7: transform.rotate(270); transform.scale(-1, 1); break;
        case 8: transform.rotate(270); break;
        default: break;
        }
        return transform.isIdentity() ? image : image.transformed(transform);
    } catch (const std::exception &) {
        *error = tr("This RAW file could not be read.");
        return {};
    }
#else
    Q_UNUSED(path)
    *error = tr("This build cannot read RAW files.");
    return {};
#endif
}

// --- Dispatch --------------------------------------------------------------

QStringList ExtraFormats::suffixes()
{
    static const QStringList list = [] {
        QStringList all = allSuffixes().values();
        all.sort();
        return all;
    }();
    return list;
}

bool ExtraFormats::isExtraSuffix(const QString &suffix)
{
    static const QSet<QString> set = allSuffixes();
    return set.contains(suffix.toLower());
}

bool ExtraFormats::isExtra(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (!isExtraSuffix(suffix))
        return false;
    static const QSet<QByteArray> qt = [] {
        const auto list = QImageReader::supportedImageFormats();
        return QSet<QByteArray>(list.begin(), list.end());
    }();
    return !qt.contains(suffix.toLatin1());
}

QByteArray ExtraFormats::suffixFromContent(const QByteArray &head)
{
    auto starts = [&head](const char *magic, int length) {
        return head.startsWith(QByteArray::fromRawData(magic, length));
    };
    QByteArray suffix;
    if (starts("DDS ", 4)) {
        suffix = "dds";
    } else if (starts("8BPS", 4)) {
        suffix = "psd";
    } else if (starts("#?RADIANCE", 10) || starts("#?RGBE", 6)) {
        suffix = "hdr";
    } else if (starts("\x76\x2f\x31\x01", 4)) {
        suffix = "exr";
    } else if (starts("\xff\x0a", 2) || starts("\0\0\0\x0cJXL \r\n\x87\n", 12)) {
        suffix = "jxl";
    } else if (starts("\0\0\0\x0cjP  \r\n\x87\n", 12)) {
        suffix = "jp2";
    } else if (starts("\xff\x4f\xff\x51", 4)) {
        suffix = "j2k";
    } else if (starts("II\xbc\x01", 4)) {
        suffix = "jxr";
    } else if (head.size() >= 12 && head.mid(4, 4) == "ftyp") {
        // An ISO media file: the major brand, then (after a version) the compatible ones.
        const quint32 box = be32(reinterpret_cast<const uchar *>(head.constData()));
        QList<QByteArray> brands{head.mid(8, 4)};
        for (qint64 at = 16; at + 4 <= qMin<qint64>(box, head.size()); at += 4)
            brands << head.mid(int(at), 4);
        if (brands.contains("avif") || brands.contains("avis"))
            suffix = "avif";
        else if (brands.contains("heic") || brands.contains("heix") || brands.contains("heim")
                 || brands.contains("heis") || brands.contains("mif1"))
            suffix = "heic";
    }
    return isExtraSuffix(QString::fromLatin1(suffix)) ? suffix : QByteArray();
}

QImage ExtraFormats::read(const QString &path, const QSize &bound, QSize *fullSize, QString *error)
{
    QString last;
    QImage image;
    QSize full;
    const QString suffix = QFileInfo(path).suffix().toLower();

    // 1. The system.
    if (systemSuffixes().contains(suffix)) {
        QString problem;
        image = readWithSystem(path, bound, &full, &problem);
        if (image.isNull())
            last = problem;
    }
    // 2. Libraries found at build time.
    if (image.isNull() && librarySuffixes().contains(suffix)) {
        QString problem;
        image = readWithLibraries(path, &problem);
        if (!image.isNull())
            full = image.size();
        else if (!problem.isEmpty())
            last = problem;
    }
    // 3. Readers of our own.
    if (image.isNull()) {
        QString problem;
        const bool rawKind = rawSuffixes().contains(suffix);
        if (suffix == QLatin1String("dds") || suffix == QLatin1String("hdr") || suffix == QLatin1String("psd")) {
            const QByteArray bytes = readFile(path, &problem);
            if (!bytes.isEmpty()) {
                image = suffix == QLatin1String("dds") ? readDds(bytes, &problem)
                        : suffix == QLatin1String("hdr") ? readRadianceHdr(bytes, &problem)
                                                         : readPsd(bytes, &problem);
            }
        } else if (rawKind) {
            image = rawPreview(path, &problem);
        }
        if (!image.isNull())
            full = image.size();
        else if (!problem.isEmpty())
            last = problem;
    }
    if (image.isNull()) {
        *error = last.isEmpty() ? tr("This format cannot be read by this build of Revelio.") : last;
        return {};
    }
    if (fullSize)
        *fullSize = full.isValid() ? full : image.size();
    if (bound.isValid() && !bound.isEmpty() && (image.width() > bound.width() || image.height() > bound.height()))
        image = image.scaled(bound, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

namespace {
// The size a built-in reader would give, from the start of the file alone.
QSize headerSize(const QString &path, const QString &suffix)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    if (suffix == QLatin1String("dds")) {
        const QByteArray head = file.read(148);
        const uchar *p = reinterpret_cast<const uchar *>(head.constData());
        if (head.size() < 128 || std::memcmp(p, "DDS ", 4) != 0)
            return {};
        const quint32 height = le32(p + 12), width = le32(p + 16);
        return sizeAllowed(width, height) ? QSize(int(width), int(height)) : QSize();
    }
    if (suffix == QLatin1String("psd")) {
        const QByteArray head = file.read(26);
        const uchar *p = reinterpret_cast<const uchar *>(head.constData());
        if (head.size() < 26 || std::memcmp(p, "8BPS", 4) != 0 || be16(p + 4) != 1)
            return {};
        const quint32 height = be32(p + 14), width = be32(p + 18);
        return sizeAllowed(width, height) ? QSize(int(width), int(height)) : QSize();
    }
    if (suffix == QLatin1String("hdr")) {
        // Header lines until an empty line, then the resolution line.
        const QByteArray head = file.read(4096);
        if (!head.startsWith("#?RADIANCE") && !head.startsWith("#?RGBE"))
            return {};
        const QList<QByteArray> lines = head.split('\n');
        for (qsizetype i = 0; i + 1 < lines.size(); ++i) {
            if (!lines.at(i).trimmed().isEmpty())
                continue;
            const QList<QByteArray> parts = lines.at(i + 1).trimmed().split(' ');
            if (parts.size() != 4)
                return {};
            const int height = parts[1].toInt(), width = parts[3].toInt();
            return sizeAllowed(width, height) ? QSize(width, height) : QSize();
        }
    }
    return {};
}

#ifdef REVELIO_HAVE_EXIV2
// The picture a RAW file shows is its largest preview; its size is in the metadata.
QSize rawPreviewSize(const QString &path)
{
    try {
        auto file = Exiv2::ImageFactory::open(QFile::encodeName(path).toStdString());
        if (!file.get())
            return {};
        file->readMetadata();
        Exiv2::PreviewManager manager(*file);
        qint64 best = 0;
        QSize size;
        for (const auto &properties : manager.getPreviewProperties()) {
            if (properties.extension_ != ".jpg" && properties.extension_ != ".tif")
                continue;
            const qint64 area = qint64(properties.width_) * properties.height_;
            if (area > best) {
                best = area;
                size = QSize(int(properties.width_), int(properties.height_));
            }
        }
        const auto it = file->exifData().findKey(Exiv2::ExifKey("Exif.Image.Orientation"));
        const int orientation = it == file->exifData().end() ? 1 : QString::fromStdString(it->toString()).toInt();
        return orientation >= 5 && orientation <= 8 ? size.transposed() : size;
    } catch (const std::exception &) {
        return {};
    }
}
#endif
} // namespace

QSize ExtraFormats::size(const QString &path)
{
    // The header says it where there is one to read: decoding a picture to learn its size is
    // slow for a folder of them, and holds the whole picture meanwhile.
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (systemSuffixes().contains(suffix)) {
        const QSize known = systemSize(path);
        if (known.isValid())
            return known;
    }
    if (!librarySuffixes().contains(suffix)) {
        const QSize known = headerSize(path, suffix);
        if (known.isValid())
            return known;
#ifdef REVELIO_HAVE_EXIV2
        if (rawSuffixes().contains(suffix)) {
            const QSize raw = rawPreviewSize(path);
            if (raw.isValid())
                return raw;
        }
#endif
    }
    QSize full;
    QString error;
    const QImage image = read(path, QSize(64, 64), &full, &error);
    return image.isNull() ? QSize() : full;
}

QImage ExtraFormats::loadAny(const QString &path, int maxSide, QString *error)
{
    QString problem;
    if (isExtra(path)) {
        const QSize bound = maxSide > 0 ? QSize(maxSide, maxSide) : QSize();
        const QImage image = read(path, bound, nullptr, &problem);
        if (error)
            *error = problem;
        return image;
    }
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const QSize full = reader.size();
    if (maxSide > 0 && full.isValid() && (full.width() > maxSide || full.height() > maxSide))
        reader.setScaledSize(full.scaled(maxSide, maxSide, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (error)
        *error = reader.errorString();
    return image;
}

QSize ExtraFormats::pictureSize(const QString &path)
{
    static FileFactCache<QSize> sizes;
    return sizes.value(path, [&path] {
        if (isExtra(path))
            return size(path);
        QImageReader reader(path); // reads the header only
        const QSize stored = reader.size();
        // Upright, as it is shown: a portrait photo stored on its side is portrait.
        return stored.isValid() && (reader.transformation() & QImageIOHandler::TransformationRotate90)
                   ? stored.transposed()
                   : stored;
    });
}

QString ExtraFormats::describe()
{
    QStringList parts;
    if (!systemSuffixes().isEmpty())
        parts << tr("system codecs (%1)").arg(systemSuffixes().join(QLatin1Char(' ')));
    if (!librarySuffixes().isEmpty())
        parts << tr("libraries (%1)").arg(librarySuffixes().join(QLatin1Char(' ')));
    parts << tr("built in (%1)").arg(portableSuffixes().join(QLatin1Char(' ')));
    return parts.join(QStringLiteral("; "));
}
