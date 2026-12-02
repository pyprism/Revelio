# Revelio

Lightweight, memory-efficient, cross-platform image viewer written in Qt/C++.

**Status:** early development.

## Features

- Open files or folders, drag and drop, recent items, command line
- Browse in natural order; sort by name, date, size, dimensions or type; filter by name;
  include subfolders; folder changes are picked up automatically
- Fit to window, width or height; rotate and flip without touching the file
- Scroll or pinch zooms at the pointer; drag pans (trackpad scrolling can be set to pan)
- GIF and WebP animation, multi-page TIFF, SVG
- EXIF information (Exiv2), histogram, pixel color inspector (RGB, hex, HSL and nearest color name)
- Slideshow, side-by-side comparison, duplicate and similar-image finder
- Rename, copy, move, trash, copy to clipboard, print, save a copy
- Preferences, light and dark themes (Qt 6.8 or newer), configurable keyboard shortcuts and command search

Images are decoded at screen size and in full only when zoomed in.

## Install

Release packages are attached to each GitHub release:

- **Windows:** installer (`.exe`) for amd64 and arm64
- **Linux:** `.deb`, `.rpm` and AppImage for amd64 and arm64
- **macOS:** `.dmg` for Apple silicon

Packages bundle Qt 6.10 or newer, except `.deb` and `.rpm`, which use the Qt of the distribution.
The theme setting is therefore missing where that Qt is older than 6.8 (for example Ubuntu 24.04).

## Build and run

Requires CMake 3.22+, a C++17 compiler and Qt 6.4+ with the Widgets, SVG, Network and
PrintSupport modules (and DBus on Linux). WebP and TIFF need Qt Image Formats.
If Exiv2 is not installed, its source is downloaded and built on first configure, so that step
needs network access (`-DREVELIO_WITH_EXIV2=OFF` skips Exiv2; `-DREVELIO_SYSTEM_EXIV2=OFF`
always builds the downloaded copy). The finished program makes no network connections.
`ccache` and Ninja are used if installed.

```bash
./run.sh [file or folder]
./run.sh --help
```

The version is taken from the latest git tag (`v1.2.3`); builds after it show `1.2.3-dev`.
Without git, pass `-DREVELIO_VERSION=1.2.3` to CMake.

Tests: `ctest --test-dir build/Debug --output-on-failure`

## Unsigned builds

Release packages are not signed with a developer certificate.
This includes the Linux packages.

- **macOS:** after copying the app to Applications, run
  `xattr -dr com.apple.quarantine /Applications/Revelio.app`
- **Windows:** SmartScreen may warn; choose "More info", then "Run anyway".

## License

Copyright (C) 2026 Ashutosh Das

This program is free software; you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation; either version 2 of the License, or (at your option) any later version.
It is distributed WITHOUT ANY WARRANTY. See [LICENSE](LICENSE).

## Credits

Icon by [Azland Studio on Flaticon](https://www.flaticon.com/free-icon/gallery_10054280).
The icon is under Flaticon's license, not the GPL.
