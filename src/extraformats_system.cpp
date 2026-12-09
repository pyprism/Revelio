// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// The operating system's own image codecs: ImageIO on macOS, the Windows Imaging
// Component on Windows. They read whatever the system has (on macOS: AVIF, JPEG XL,
// OpenEXR, many camera RAW formats, Photoshop, Radiance HDR, DDS, JPEG 2000).
// Elsewhere there is nothing here.

#include "extraformats.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>

#include <utility>

#if defined(Q_OS_MACOS)

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

namespace {

struct CfString
{
    explicit CfString(const char *text)
        : ref(CFStringCreateWithCString(nullptr, text, kCFStringEncodingUTF8)) {}
    ~CfString() { if (ref) CFRelease(ref); }
    CFStringRef ref;
};

QSet<QString> systemTypes()
{
    QSet<QString> set;
    CFArrayRef types = CGImageSourceCopyTypeIdentifiers();
    if (!types)
        return set;
    char buffer[256];
    for (CFIndex i = 0; i < CFArrayGetCount(types); ++i) {
        if (CFStringGetCString(static_cast<CFStringRef>(CFArrayGetValueAtIndex(types, i)), buffer,
                               sizeof buffer, kCFStringEncodingUTF8))
            set.insert(QString::fromUtf8(buffer));
    }
    CFRelease(types);
    return set;
}

} // namespace

QStringList ExtraFormats::systemSuffixes()
{
    static const QStringList list = [] {
        const QSet<QString> types = systemTypes();
        auto has = [&types](const char *type) { return types.contains(QLatin1String(type)); };
        QStringList out;
        if (has("public.avif")) out << "avif";
        if (has("public.jpeg-xl")) out << "jxl";
        if (has("com.ilm.openexr-image")) out << "exr";
        if (has("public.radiance")) out << "hdr";
        if (has("com.adobe.photoshop-image")) out << "psd";
        if (has("com.microsoft.dds")) out << "dds";
        if (has("public.jpeg-2000")) out << "jp2" << "j2k" << "jpx";
        if (has("public.heic")) out << "heic" << "heif" << "hif";
        bool raw = false;
        for (const QString &type : types)
            raw |= type.contains(QLatin1String("raw-image"));
        if (raw) {
            out << "cr2" << "crw" << "cr3" << "nef" << "nrw" << "arw" << "srf" << "sr2" << "raf" << "orf"
                << "rw2" << "rwl" << "pef" << "dng" << "erf" << "mrw" << "kdc" << "dcr" << "3fr"
                << "mef" << "mos" << "raw" << "srw" << "iiq" << "gpr" << "x3f";
        }
        return out;
    }();
    return list;
}

QImage ExtraFormats::readWithSystem(const QString &path, const QSize &bound, QSize *fullSize, QString *error)
{
    const QByteArray native = QFile::encodeName(path);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8 *>(native.constData()), native.size(), false);
    if (!url) {
        *error = QCoreApplication::translate("ExtraFormats", "The file name is not valid.");
        return {};
    }
    CGImageSourceRef source = CGImageSourceCreateWithURL(url, nullptr);
    CFRelease(url);
    if (!source) {
        *error = QCoreApplication::translate("ExtraFormats", "The system cannot read this file.");
        return {};
    }
    auto release = qScopeGuard([source] { CFRelease(source); });
    if (CGImageSourceGetCount(source) < 1) {
        *error = QCoreApplication::translate("ExtraFormats", "The system found no picture in this file.");
        return {};
    }

    // Size and orientation of the stored picture.
    int width = 0, height = 0, orientation = 1;
    if (CFDictionaryRef properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr)) {
        auto number = [properties](CFStringRef key) {
            int value = 0;
            if (auto *n = static_cast<CFNumberRef>(CFDictionaryGetValue(properties, key)))
                CFNumberGetValue(n, kCFNumberIntType, &value);
            return value;
        };
        width = number(kCGImagePropertyPixelWidth);
        height = number(kCGImagePropertyPixelHeight);
        orientation = qMax(1, number(kCGImagePropertyOrientation));
        CFRelease(properties);
    }
    if (width <= 0 || height <= 0) {
        *error = QCoreApplication::translate("ExtraFormats", "The picture has an unsupported size.");
        return {};
    }
    const bool turned = orientation >= 5 && orientation <= 8;
    if (fullSize)
        *fullSize = turned ? QSize(height, width) : QSize(width, height);

    // Decode at most the size asked for, upright. The system scales while decoding, to a
    // longest side, so find the longest side of the upright picture fitted in the bound.
    const QSize upright = turned ? QSize(height, width) : QSize(width, height);
    QSize target = upright;
    if (bound.isValid() && !bound.isEmpty()
        && (upright.width() > bound.width() || upright.height() > bound.height()))
        target = upright.scaled(bound, Qt::KeepAspectRatio).expandedTo({1, 1});
    const int longest = qMin(qMax(target.width(), target.height()), 32768);
    const int sideValue = longest;
    CFNumberRef side = CFNumberCreate(nullptr, kCFNumberIntType, &sideValue);
    const void *keys[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform,
                          kCGImageSourceThumbnailMaxPixelSize};
    const void *values[] = {kCFBooleanTrue, kCFBooleanTrue, side};
    CFDictionaryRef options = CFDictionaryCreate(nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
                                                 &kCFTypeDictionaryValueCallBacks);
    CGImageRef image = CGImageSourceCreateThumbnailAtIndex(source, 0, options);
    CFRelease(options);
    CFRelease(side);
    if (!image) {
        *error = QCoreApplication::translate("ExtraFormats", "The system could not decode this picture.");
        return {};
    }
    const int w = int(CGImageGetWidth(image)), h = int(CGImageGetHeight(image));
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    if (out.isNull()) {
        CGImageRelease(image);
        *error = QCoreApplication::translate("ExtraFormats", "Not enough memory for the picture.");
        return {};
    }
    out.fill(Qt::transparent);
    CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(out.bits(), size_t(w), size_t(h), 8, size_t(out.bytesPerLine()),
                                                 colors, kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
    CGColorSpaceRelease(colors);
    if (!context) {
        CGImageRelease(image);
        *error = QCoreApplication::translate("ExtraFormats", "The picture could not be drawn.");
        return {};
    }
    CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
    CGContextRelease(context);
    CGImageRelease(image);
    return out;
}

QSize ExtraFormats::systemSize(const QString &path)
{
    const QByteArray native = QFile::encodeName(path);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8 *>(native.constData()), native.size(), false);
    if (!url)
        return {};
    CGImageSourceRef source = CGImageSourceCreateWithURL(url, nullptr);
    CFRelease(url);
    if (!source)
        return {};
    auto release = qScopeGuard([source] { CFRelease(source); });
    CFDictionaryRef properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr);
    if (!properties)
        return {};
    auto number = [properties](CFStringRef key) {
        int value = 0;
        if (auto *n = static_cast<CFNumberRef>(CFDictionaryGetValue(properties, key)))
            CFNumberGetValue(n, kCFNumberIntType, &value);
        return value;
    };
    const int width = number(kCGImagePropertyPixelWidth), height = number(kCGImagePropertyPixelHeight);
    const int orientation = number(kCGImagePropertyOrientation);
    CFRelease(properties);
    if (width <= 0 || height <= 0)
        return {};
    return orientation >= 5 && orientation <= 8 ? QSize(height, width) : QSize(width, height);
}

#elif defined(Q_OS_WIN)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

// Whatever codecs Windows has installed (HEIF, AV1 and JPEG XL come from Microsoft Store
// extensions, RAW from the camera makers' or Microsoft's RAW extension). Which of these
// exist is only known when a file is opened, so every candidate is listed.
QStringList ExtraFormats::systemSuffixes()
{
    return {"avif", "jxl", "heic", "heif", "hif", "dds", "jp2", "j2k", "jpx", "cr2", "crw", "nef", "nrw",
            "arw", "srf", "sr2", "raf", "orf", "rw2", "pef", "dng", "erf", "mrw", "kdc", "dcr", "3fr", "mef",
            "mos", "raw", "srw", "iiq", "x3f", "wdp", "jxr"};
}

QImage ExtraFormats::readWithSystem(const QString &path, const QSize &bound, QSize *fullSize, QString *error)
{
    const QString problem = QCoreApplication::translate("ExtraFormats", "Windows has no codec for this file.");
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool initialized = SUCCEEDED(init);
    auto uninitialize = qScopeGuard([initialized] { if (initialized) CoUninitialize(); });

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        *error = problem;
        return {};
    }
    ComPtr<IWICBitmapDecoder> decoder;
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    if (FAILED(factory->CreateDecoderFromFilename(native.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder))) {
        *error = problem;
        return {};
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width = 0, height = 0;
    if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) || !width || !height) {
        *error = problem;
        return {};
    }
    // The camera's orientation (EXIF 1 to 8), which Windows does not apply by itself.
    int orientation = 1;
    if (ComPtr<IWICMetadataQueryReader> query; SUCCEEDED(frame->GetMetadataQueryReader(&query))) {
        for (const wchar_t *name : {L"System.Photo.Orientation", L"/app1/ifd/{ushort=274}"}) {
            PROPVARIANT value;
            PropVariantInit(&value);
            if (SUCCEEDED(query->GetMetadataByName(name, &value)) && value.vt == VT_UI2
                && value.uiVal >= 1 && value.uiVal <= 8)
                orientation = value.uiVal;
            PropVariantClear(&value);
            if (orientation != 1)
                break;
        }
    }
    ComPtr<IWICBitmapSource> source = frame;
    // Two steps at most, in this order: a turn, then a mirror (5 and 7 are both).
    const auto transform = [&](WICBitmapTransformOptions options) {
        ComPtr<IWICBitmapFlipRotator> rotator;
        if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator))
            && SUCCEEDED(rotator->Initialize(source.Get(), options)))
            source = rotator;
    };
    switch (orientation) {
    case 2: transform(WICBitmapTransformFlipHorizontal); break;
    case 3: transform(WICBitmapTransformRotate180); break;
    case 4: transform(WICBitmapTransformFlipVertical); break;
    case 5: transform(WICBitmapTransformRotate90); transform(WICBitmapTransformFlipHorizontal); break;
    case 6: transform(WICBitmapTransformRotate90); break;
    case 7: transform(WICBitmapTransformRotate270); transform(WICBitmapTransformFlipHorizontal); break;
    case 8: transform(WICBitmapTransformRotate270); break;
    default: break;
    }
    // The size of what the steps made, whether or not each of them worked.
    source->GetSize(&width, &height);
    if (fullSize)
        *fullSize = QSize(int(width), int(height));
    UINT outWidth = width, outHeight = height;
    if (bound.isValid() && !bound.isEmpty() && (width > UINT(bound.width()) || height > UINT(bound.height()))) {
        const QSize scaled = QSize(int(width), int(height)).scaled(bound, Qt::KeepAspectRatio);
        outWidth = UINT(qMax(1, scaled.width()));
        outHeight = UINT(qMax(1, scaled.height()));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler))
            && SUCCEEDED(scaler->Initialize(source.Get(), outWidth, outHeight, WICBitmapInterpolationModeFant)))
            source = scaler;
        else {
            outWidth = width;
            outHeight = height;
        }
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                        nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        *error = problem;
        return {};
    }
    QImage image(int(outWidth), int(outHeight), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull() || FAILED(converter->CopyPixels(nullptr, UINT(image.bytesPerLine()),
                                                        UINT(image.sizeInBytes()), image.bits()))) {
        *error = QCoreApplication::translate("ExtraFormats", "The picture could not be decoded.");
        return {};
    }
    return image;
}

QSize ExtraFormats::systemSize(const QString &)
{
    return {}; // read() gives it, reduced
}

#else

QStringList ExtraFormats::systemSuffixes()
{
    return {};
}

QImage ExtraFormats::readWithSystem(const QString &, const QSize &, QSize *, QString *)
{
    return {};
}

QSize ExtraFormats::systemSize(const QString &)
{
    return {};
}

#endif
