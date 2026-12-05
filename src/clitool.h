// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QString>

// The revelio command for terminals, where no installer provides it: on macOS a link to
// the script in the app bundle, for a Linux AppImage a link to the AppImage. (The Linux
// packages install /usr/bin/revelio; the Windows installer puts it on the PATH.)
namespace CommandLineTool {

QString target(); // what the command runs; empty where nothing needs installing
QString link();   // where the command is put
bool isInstalled();
// Makes the link; on macOS it asks for an administrator's password when needed.
// Returns an error message, or an empty string.
QString install();
bool linkFolderIsOnPath();

} // namespace CommandLineTool
