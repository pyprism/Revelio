// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QString>

namespace SettingsIO {

// Portable mode keeps all settings in a "revelio-data" folder next to the program
// instead of the user's profile. It is on when `forced` is true or a file named
// "revelio.portable" sits next to the program (on macOS, next to the .app).
// Call right after the application object is created, before reading any setting.
// Returns true if portable mode is on.
bool usePortableStorage(bool forced);

// Settings go to and come from a plain INI file. Window layout and the last
// opened image are not part of it. Both return an error text, or an empty string.
QString exportSettings(const QString &path);
QString importSettings(const QString &path);

// Installed memory in bytes, or 0 if the system does not say.
qint64 physicalMemory();

} // namespace SettingsIO
