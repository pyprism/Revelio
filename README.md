# Revelio [![Tests](https://github.com/pyprism/Revelio/actions/workflows/tests.yml/badge.svg)](https://github.com/pyprism/Revelio/actions/workflows/tests.yml) [![Release](https://github.com/pyprism/Revelio/actions/workflows/release.yml/badge.svg)](https://github.com/pyprism/Revelio/actions/workflows/release.yml) ![GitHub Downloads (all assets, all releases)](https://img.shields.io/github/downloads/pyprism/Revelio/total)


Lightweight, memory-efficient, cross-platform image viewer written in Qt/C++.

## Features

**Browsing**
- Open files, folders, drag and drop, recent items, standard input (`revelio -`), command line
- Tabs, each with its own folder, filter and position; windows and tabs can be restored on start
- Open an image from an http or https address (asks first; Revelio makes no other network connections)
- Natural order; sort by name, modified or created date, EXIF date taken, size, dimensions or type
- Filter and search by name, extension, date, size, dimensions, shape and camera; saved searches
- File list panel, favorites (images and folders), subfolders, automatic pickup of folder changes
- Unreadable files are skipped when stepping through a folder

**Viewing**
- Fit to window, width or height; zoom at the pointer by scroll or pinch; scroll bars; optional animated zoom
- Rotate by quarter turns or any angle up to 45°, flip, show the original; none of it touches the file
- Guides (thirds, grid), loupe, highlight of clipped shadows and highlights, region selection (Shift + drag)
- GIF and WebP animation with frame stepping, frame counter, loop modes and "save all frames"; multi-page TIFF; SVG
- Slideshow with optional fade; side-by-side comparison; blend and pixel-difference overlay; contact sheets
- EXIF and IPTC information (XMP only with an Exiv2 built with it), color profile name, histogram (also of a region), pixel color inspector
  (RGB, hex, HSL and nearest color name)
- Show where a photo was taken: opens openstreetmap.org in your web browser with the photo's position,
  after asking

**Files**
- Rename, copy, move, trash, copy to clipboard, print (fit, fill or custom size), save a copy
  (optionally with metadata)
- Select several files: batch rename, copy, move, trash, and convert, resize or rotate copies,
  with progress and cancel
- Undo for rename, move, copy, trash and conversions
- Resize for sharing (leaves out all metadata, including location)
- Duplicate and similar-image finder with review before anything is removed

**Settings**
- Preferences, light and dark themes (Qt 6.8 or newer), accent color, configurable keyboard shortcuts,
  command search
- Low-memory and power-saving modes; choose which image formats are shown
- Export and import settings; portable mode (`--portable`, or a file named `revelio.portable` next to the program)

## Image formats

Whatever Qt's image plugins read: JPEG, PNG, GIF, BMP, ICO and SVG, plus WebP, TIFF and TGA with the
Qt Image Formats add-on. Beyond that, tried only for files Qt cannot read:

| Format | macOS | Windows | Linux |
|---|---|---|---|
| AVIF, JPEG XL | system codecs | system codecs, if the Microsoft Store extensions are installed | libavif, libjxl (when installed at build time) |
| HEIC | system codecs | system codecs, if the Microsoft Store extensions are installed | not built in |
| OpenEXR | system | not yet | OpenEXR (when installed at build time) |
| Camera RAW (CR2, NEF, ARW, DNG, ORF, RAF, RW2 and more) | full decode by the system | system codec if installed; else the preview | the JPEG preview inside the file |
| Photoshop (flattened), Radiance HDR | system | built in | built in |
| DDS | system | system codec; else built in | built in |
| JPEG 2000 | system | system codec if installed | not built in |
| JPEG XR | not yet | system codec | not built in |

RAW files are shown through the full-size JPEG preview that nearly every camera stores in them unless the
system decodes RAW itself; Revelio does not develop RAW data. HDR pictures (EXR, Radiance) are tone mapped.
Files in these formats browse, sort, filter, convert and compare like any other. **Tools > Image Formats**
shows what a particular build can read.

Images are kept in memory at screen size and loaded in full only when zoomed in.

## Install

Release packages are attached to each GitHub release:

- **Windows:** installer (`.exe`) for amd64 and arm64
- **Linux:** `.deb`, `.rpm` and AppImage for amd64 and arm64
- **macOS:** `.dmg` for Apple silicon

Packages bundle Qt 6.10 or newer, except `.deb` and `.rpm`, which use the Qt of the distribution.
The theme setting is therefore missing where that Qt is older than 6.8 (for example Ubuntu 24.04).
The Windows, macOS and AppImage packages do not read XMP metadata.

## Build and run

Requires CMake 3.22+, a C++17 compiler and Qt 6.4+ with the Widgets, SVG, Network and
PrintSupport modules (and DBus on Linux). WebP, TIFF and TGA need Qt Image Formats. The tests also
need the Qt Test module; `-DBUILD_TESTING=OFF` leaves them out.
On Linux, libavif, libjxl (found through pkg-config) and OpenEXR are used if installed;
`-DREVELIO_WITH_AVIF=OFF`, `-DREVELIO_WITH_JXL=OFF` and `-DREVELIO_WITH_EXR=OFF` turn them off.
If Exiv2 is not installed, its source is downloaded and built on first configure, so that step
needs network access (`-DREVELIO_WITH_EXIV2=OFF` skips Exiv2; `-DREVELIO_SYSTEM_EXIV2=OFF`
always builds the downloaded copy). The finished program makes no network connections unless you ask it to open a web address
(showing a photo's location hands that address to your web browser).
`ccache` and Ninja are used if installed.

```bash
./run.sh [file or folder]
./run.sh --help
```

The version is taken from the latest git tag (`v1.2.3`); builds after it show `1.2.3-dev`.
Without git, pass `-DREVELIO_VERSION=1.2.3` to CMake.

Tests: `ctest --test-dir build/Debug --output-on-failure`

## Command line

```
revelio [options] [files or folders...]
revelio -                   read one image from standard input
revelio https://host/a.png  download and open one image, after asking
```

Standard input and web addresses accept what Qt reads and the formats in the table above, except
camera RAW.

Options: `--fullscreen`, `--slideshow`, `--slideshow-interval <seconds>`, `--fit`, `--zoom <percent>`,
`--sort name|modified|size|created|dimensions|type|captured`, `--recursive`, `--folder <path>`,
`--no-preload`, `--new-window`, `--portable`. `--fit`, `--sort` and `--recursive` apply to that run only.

## Color management

Revelio converts images that carry an embedded color profile (ICC) to sRGB for display; the profile name
is shown in the information panel, and **View > Aids > Apply Embedded Color Profiles** switches the
conversion off to see an image as stored. Revelio does not read the monitor's own profile. What the
operating system does with sRGB output for a particular screen depends on the platform; Revelio neither
controls nor checks it.
Saved copies keep a profile (converted to sRGB). HDR and wide-gamut display output are not supported.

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
