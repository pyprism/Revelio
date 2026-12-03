// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "imageloader.h"

#include <QDateTime>
#include <QSize>

#include <optional>

// File, image and (when built with Exiv2) EXIF, IPTC and XMP properties.
// Safe to call from a worker thread.
MetadataRows readMetadata(const LoadResult &result);

// Call once from the main thread before any other thread reads metadata.
void initializeMetadata();

// Latitude and longitude in degrees, if the file records them.
std::optional<std::pair<double, double>> gpsPosition(const QString &path);

// A few EXIF fields, read from the start of the file only. Empty when the file
// has none, or when Revelio was built without Exiv2.
struct ExifSummary
{
    QDateTime captured;
    QString camera; // make and model
    QString lens;
    bool hasGps = false;
};
ExifSummary readExifSummary(const QString &path);

// Whether copyMetadata() can work in this build (needs Exiv2).
bool canCopyMetadata();
// Copies EXIF, IPTC and XMP from `source` into the already written image `target`.
// The picture was saved upright, so the orientation tag is reset and the stored
// pixel size and embedded preview are updated or removed. Returns an error, or an
// empty string.
QString copyMetadata(const QString &source, const QString &target, const QSize &newSize);
