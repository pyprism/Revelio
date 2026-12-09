// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

// Image formats that Qt's own plugins do not read. They are tried only for a file
// whose suffix Qt cannot handle, in this order:
//   1. the system's codecs (ImageIO on macOS, the Windows Imaging Component),
//   2. optional libraries found when Revelio was built (libavif, libjxl, OpenEXR),
//   3. readers of our own: DDS, Radiance HDR, Photoshop (flattened), and camera RAW
//      through the JPEG preview that nearly every RAW file carries (needs Exiv2).
// Safe to call from worker threads.
namespace ExtraFormats {

// Suffixes (lower case, no dot) that this build may be able to read beyond Qt's.
QStringList suffixes();
// True if `path` has such a suffix and Qt has no reader for it.
bool isExtra(const QString &path);
bool isExtraSuffix(const QString &suffix);
// For data without a file name (standard input, downloads): the suffix of one of these
// formats, recognized from the first bytes of the file (64 are enough), or empty if it
// is none that this build may read. Camera RAW is not recognized: much of it looks like TIFF.
QByteArray suffixFromContent(const QByteArray &head);

// Decodes the picture. With a non-empty `bound` the result may be reduced to fit it
// (not larger than the file's own size). `fullSize` receives the size of the file's
// picture. Returns a null image and fills `error` on failure.
QImage read(const QString &path, const QSize &bound, QSize *fullSize, QString *error);
// Size of the picture without keeping it, or an invalid size.
QSize size(const QString &path);
// For any file Revelio can show: Qt's readers first, then the ones above. `maxSide`
// limits the longer side of the result (0 = no limit); orientation is applied.
QImage loadAny(const QString &path, int maxSide, QString *error = nullptr);
QSize pictureSize(const QString &path);

// One line for the format diagnostics: which sources of formats this build has.
QString describe();

// The readers of our own, public so that they can be tested.
QImage readDds(const QByteArray &data, QString *error);
QImage readRadianceHdr(const QByteArray &data, QString *error);
QImage readPsd(const QByteArray &data, QString *error);
// The largest JPEG preview inside a camera RAW file, turned upright. Needs Exiv2.
QImage rawPreview(const QString &path, QString *error);

// Parts that other files provide, depending on the platform and the build.
QImage readWithSystem(const QString &path, const QSize &bound, QSize *fullSize, QString *error);
QStringList systemSuffixes();
// Upright size from the system's reading of the header alone, or an invalid size.
QSize systemSize(const QString &path);
QImage readWithLibraries(const QString &path, QString *error);
QStringList librarySuffixes();

} // namespace ExtraFormats
