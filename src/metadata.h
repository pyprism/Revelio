// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "imageloader.h"

#include <optional>

// File, image and (when built with Exiv2) EXIF, IPTC and XMP properties.
// Safe to call from a worker thread.
MetadataRows readMetadata(const LoadResult &result);

// Call once from the main thread before any other thread reads metadata.
void initializeMetadata();

// Latitude and longitude in degrees, if the file records them.
std::optional<std::pair<double, double>> gpsPosition(const QString &path);
