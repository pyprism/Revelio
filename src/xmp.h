// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// The few metadata fields Revelio writes, read and changed in the bytes themselves: the
// XMP rating, and the EXIF orientation of JPEG files. Everything else in a packet or a
// file stays as it was, byte for byte, and a packet keeps its length when its padding
// allows. This needs no metadata library, so it works in every build. Pure functions,
// safe on any thread.
namespace Xmp {

// Ratings as XMP records them: -1 rejected, 0 none, 1 to 5 stars.
inline constexpr int kRejected = -1;

// The rating in a packet: xmp:Rating, else MicrosoftPhoto:Rating. None if neither.
std::optional<int> rating(const QByteArray &packet);
// The packet with this rating; 0 removes it. A MicrosoftPhoto:Rating already there is
// kept in step. An empty packet gives a new one (with room to grow, as files embed
// them). None if the packet cannot be understood: writing nothing is better than losing
// what it holds.
std::optional<QByteArray> withRating(const QByteArray &packet, int rating);
// The packet with its tiff:Orientation changed, if it has one; otherwise unchanged.
// None if the packet cannot be understood.
std::optional<QByteArray> withOrientation(const QByteArray &packet, int orientation);
// True if the packet records no property at all, so a sidecar holding it can go.
bool isEmpty(const QByteArray &packet);
// The contents of a new sidecar file that records only this rating.
QByteArray sidecar(int rating);

// Stars as text: "★★★☆☆", "rejected", or empty for none.
QString describe(int rating);

namespace Jpeg {
bool isJpeg(const QByteArray &bytes);
// Where the compressed picture starts (the start-of-scan marker), or -1 if `bytes`
// ends before it, as the start of a file read only in part does.
qsizetype imageDataStart(const QByteArray &jpeg);
// True if both files hold the same compressed picture (everything from the scan on).
bool samePicture(const QByteArray &a, const QByteArray &b);
// The main XMP packet, or empty.
QByteArray packet(const QByteArray &jpeg);
// The file with this packet in place of its own, or added after the EXIF block. Empty
// if it cannot be done (not a JPEG, or the packet is too large for one segment).
QByteArray withPacket(const QByteArray &jpeg, const QByteArray &packet);
// The EXIF orientation, 1 to 8; 0 if the file records none.
int orientation(const QByteArray &jpeg);
// The file with this EXIF orientation. The tag is changed where it is, added to the
// EXIF block when missing, and an EXIF block is added to a file that has none. Empty if
// it cannot be done.
QByteArray withOrientation(const QByteArray &jpeg, int orientation);
// The EXIF Rating tag (Windows writes it), if the file has one.
std::optional<int> exifRating(const QByteArray &jpeg);
// The file with EXIF Rating and RatingPercent changed where they already are.
QByteArray withExifRating(const QByteArray &jpeg, int rating);
} // namespace Jpeg

// The EXIF orientation after the picture, as shown, turns a quarter clockwise `turns`
// times (negative: counterclockwise). Mirrored orientations stay mirrored.
int turned(int orientation, int turns);

} // namespace Xmp
