// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "xmp.h"

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <functional>

// Star ratings and rejects, kept where other photo programs look for them: as XMP in a
// JPEG file itself, and in an XMP sidecar next to any other file (photo.xmp, the name
// Adobe programs use, or photo.CR2.xmp, darktable's, when photo.xmp is taken by another
// picture of the same name or already exists that way). Safe to use from any thread.
namespace Ratings {

using Xmp::kRejected;

// True if the rating is written into the file (JPEG), not a sidecar.
bool embeds(const QString &path);
// The rating, -1 (rejected) to 5. Read once, then remembered until the file or its
// sidecar changes.
int read(const QString &path);
// The rating, if read() already knows it: never touches the disk.
std::optional<int> known(const QString &path);
// Writes the rating; 0 removes it. A JPEG keeps its modification date, so that sorting
// by date does not change, and its picture data is left exactly as it was. Writes to the
// same file must not overlap: use queue() from the interface. Returns an error, or an
// empty string.
QString write(const QString &path, int rating);

// Runs `work` after the writes queued before it, on a thread shared by all windows.
void queue(std::function<void()> work);
// Waits for every queued write: call before renaming, moving or trashing files.
void waitForWrites();
// True if the file is as Revelio's last write left it: its own change, which a window
// that watches the file need not show again.
bool isOwnWrite(const QString &path, const QDateTime &modified, qint64 size);

// The sidecar that holds the rating of `path` (existing, or the name a new one gets);
// empty for files that embed it.
QString sidecarPath(const QString &path);
// Existing sidecars that belong to `path` alone, which go where it goes.
QStringList companions(const QString &path);
// Where `companion` goes when its file `from` becomes `to`.
QString companionTarget(const QString &companion, const QString &from, const QString &to);

} // namespace Ratings
