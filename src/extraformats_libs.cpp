// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Optional decoders, used when the libraries were found at build time: libavif (AVIF),
// libjxl (JPEG XL) and OpenEXR. Not used on macOS, where the system reads these.

#include "extraformats.h"

#include <QCoreApplication>
#include <QFile>
#include <QTransform>

#include <cmath>

#ifdef REVELIO_HAVE_AVIF
#include <avif/avif.h>
#endif
#ifdef REVELIO_HAVE_JXL
#include <jxl/decode.h>
#endif
#ifdef REVELIO_HAVE_EXR
#include <OpenEXR/ImfArray.h>
#include <OpenEXR/ImfRgbaFile.h>
#endif

namespace {
constexpr int kMaximumSide = 32768;
constexpr qint64 kMaximumPixels = 300LL * 1000 * 1000;
constexpr qint64 kMaximumFile = 1024LL * 1024 * 1024;

QString tr(const char *text)
{
    return QCoreApplication::translate("ExtraFormats", text);
}

#if defined(REVELIO_HAVE_AVIF) || defined(REVELIO_HAVE_JXL)
QByteArray readAll(const QString &path, QString *error)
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
#endif
}

QStringList ExtraFormats::librarySuffixes()
{
    QStringList list;
#ifdef REVELIO_HAVE_AVIF
    list << "avif" << "avifs";
#endif
#ifdef REVELIO_HAVE_JXL
    list << "jxl";
#endif
#ifdef REVELIO_HAVE_EXR
    list << "exr";
#endif
    return list;
}

#ifdef REVELIO_HAVE_AVIF
namespace {
// libavif leaves the file's rotation (irot) and mirroring (imir) to the caller. HEIF
// applies them in that order: a turn counter-clockwise, then the mirror.
QImage upright(const QImage &image, const avifImage *avif)
{
    QTransform transform;
    if (avif->transformFlags & AVIF_TRANSFORM_IROT)
        transform.rotate(-90.0 * (avif->irot.angle & 3));
    if (avif->transformFlags & AVIF_TRANSFORM_IMIR) {
#if AVIF_VERSION_MAJOR >= 1
        const int axis = avif->imir.axis;
#else
        const int axis = avif->imir.mode;
#endif
        // Axis 0 swaps top and bottom, axis 1 left and right (as libavif and macOS read it).
        transform = transform * QTransform::fromScale(axis == 1 ? -1 : 1, axis == 0 ? -1 : 1);
    }
    return transform.isIdentity() ? image : image.transformed(transform);
}
} // namespace
#endif

QImage ExtraFormats::readWithLibraries(const QString &path, QString *error)
{
    const QString suffix = path.section(QLatin1Char('.'), -1).toLower();
#ifdef REVELIO_HAVE_AVIF
    if (suffix == QLatin1String("avif") || suffix == QLatin1String("avifs")) {
        const QByteArray bytes = readAll(path, error);
        if (bytes.isEmpty())
            return {};
        avifDecoder *decoder = avifDecoderCreate();
        decoder->maxThreads = 2;
        // libavif's own limits (16384 x 16384 pixels) stay as they are; it refuses larger values.
        QImage result;
        avifResult status = avifDecoderSetIOMemory(decoder, reinterpret_cast<const uint8_t *>(bytes.constData()),
                                                   size_t(bytes.size()));
        if (status == AVIF_RESULT_OK)
            status = avifDecoderParse(decoder);
        if (status == AVIF_RESULT_OK)
            status = avifDecoderNextImage(decoder);
        if (status == AVIF_RESULT_OK) {
            avifRGBImage rgb;
            avifRGBImageSetDefaults(&rgb, decoder->image);
            rgb.format = AVIF_RGB_FORMAT_RGBA;
            rgb.depth = 8;
            // Older libavif returns nothing here; the pointer says whether it worked.
            avifRGBImageAllocatePixels(&rgb);
            if (rgb.pixels) {
                if (avifImageYUVToRGB(decoder->image, &rgb) == AVIF_RESULT_OK) {
                    result = QImage(rgb.pixels, int(rgb.width), int(rgb.height), int(rgb.rowBytes),
                                    QImage::Format_RGBA8888).copy();
                    result = upright(result, decoder->image);
                } else {
                    *error = tr("The AVIF picture could not be converted.");
                }
                avifRGBImageFreePixels(&rgb);
            } else {
                *error = tr("Not enough memory for the picture.");
            }
        } else {
            *error = tr("AVIF: %1").arg(QString::fromLatin1(avifResultToString(status)));
        }
        avifDecoderDestroy(decoder);
        return result;
    }
#endif
#ifdef REVELIO_HAVE_JXL
    if (suffix == QLatin1String("jxl")) {
        const QByteArray bytes = readAll(path, error);
        if (bytes.isEmpty())
            return {};
        JxlDecoder *decoder = JxlDecoderCreate(nullptr);
        if (!decoder) {
            *error = tr("Not enough memory for the picture.");
            return {};
        }
        JxlDecoderSubscribeEvents(decoder, JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE);
        JxlDecoderSetInput(decoder, reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size()));
        JxlDecoderCloseInput(decoder);
        const JxlPixelFormat format{4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
        QImage image;
        bool done = false;
        while (!done) {
            const JxlDecoderStatus status = JxlDecoderProcessInput(decoder);
            if (status == JXL_DEC_BASIC_INFO) {
                JxlBasicInfo info;
                if (JxlDecoderGetBasicInfo(decoder, &info) != JXL_DEC_SUCCESS || info.xsize == 0 || info.ysize == 0
                    || info.xsize > kMaximumSide || info.ysize > kMaximumSide
                    || qint64(info.xsize) * info.ysize > kMaximumPixels) {
                    *error = tr("The picture has an unsupported size.");
                    break;
                }
                image = QImage(int(info.xsize), int(info.ysize), QImage::Format_RGBA8888);
                if (image.isNull()) {
                    *error = tr("Not enough memory for the picture.");
                    break;
                }
            } else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
                size_t bytesNeeded = 0;
                if (image.isNull() || JxlDecoderImageOutBufferSize(decoder, &format, &bytesNeeded) != JXL_DEC_SUCCESS
                    || bytesNeeded != size_t(image.sizeInBytes())
                    || JxlDecoderSetImageOutBuffer(decoder, &format, image.bits(), bytesNeeded) != JXL_DEC_SUCCESS) {
                    *error = tr("The JPEG XL picture could not be prepared.");
                    image = QImage();
                    break;
                }
            } else if (status == JXL_DEC_FULL_IMAGE || status == JXL_DEC_SUCCESS) {
                done = true;
            } else {
                *error = tr("The JPEG XL picture is damaged or cut short.");
                image = QImage();
                break;
            }
        }
        JxlDecoderDestroy(decoder);
        return done ? image : QImage();
    }
#endif
#ifdef REVELIO_HAVE_EXR
    if (suffix == QLatin1String("exr")) {
        try {
            Imf::RgbaInputFile file(QFile::encodeName(path).constData());
            const Imath::Box2i window = file.dataWindow();
            const int width = window.max.x - window.min.x + 1, height = window.max.y - window.min.y + 1;
            if (width <= 0 || height <= 0 || width > kMaximumSide || height > kMaximumSide
                || qint64(width) * height > kMaximumPixels) {
                *error = tr("The picture has an unsupported size.");
                return {};
            }
            Imf::Array2D<Imf::Rgba> pixels(height, width);
            file.setFrameBuffer(&pixels[0][0] - window.min.x - qint64(window.min.y) * width, 1, size_t(width));
            file.readPixels(window.min.y, window.max.y);
            QImage image(width, height, QImage::Format_RGBA8888);
            auto toneMap = [](float v) {
                if (!(v > 0.0f))
                    return quint8(0);
                v = v / (1.0f + v); // Reinhard
                return quint8(qBound(0, int(std::pow(v, 1.0f / 2.2f) * 255.0f + 0.5f), 255));
            };
            for (int y = 0; y < height; ++y) {
                uchar *out = image.scanLine(y);
                for (int x = 0; x < width; ++x, out += 4) {
                    const Imf::Rgba &p = pixels[y][x];
                    out[0] = toneMap(float(p.r));
                    out[1] = toneMap(float(p.g));
                    out[2] = toneMap(float(p.b));
                    out[3] = quint8(qBound(0, int(float(p.a) * 255.0f + 0.5f), 255));
                }
            }
            return image;
        } catch (const std::exception &failure) {
            *error = tr("OpenEXR: %1").arg(QString::fromUtf8(failure.what()));
            return {};
        }
    }
#endif
    Q_UNUSED(path)
    Q_UNUSED(suffix)
    Q_UNUSED(error)
    return {};
}
