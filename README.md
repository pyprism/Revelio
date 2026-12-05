<p align="center">
  <img src=".github/assets/banner.png" alt="Revelio: a lightweight, cross-platform image viewer" width="100%">
</p>

<p align="center">
  <a href="https://github.com/pyprism/Revelio/actions/workflows/tests.yml"><img src="https://github.com/pyprism/Revelio/actions/workflows/tests.yml/badge.svg" alt="Tests"></a>
  <a href="https://github.com/pyprism/Revelio/actions/workflows/release.yml"><img src="https://github.com/pyprism/Revelio/actions/workflows/release.yml/badge.svg" alt="Release"></a>
  <a href="https://github.com/pyprism/Revelio/releases"><img src="https://img.shields.io/github/downloads/pyprism/Revelio/total" alt="GitHub Downloads (all assets, all releases)"></a>
  <a href="https://github.com/pyprism/Revelio/releases/latest"><img src="https://img.shields.io/github/v/release/pyprism/Revelio" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--2.0--or--later-blue" alt="License: GPL-2.0-or-later"></a>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey" alt="Platforms: Windows, macOS, Linux">
  <img src="https://img.shields.io/badge/Qt-6.4%2B-41cd52?logo=qt&logoColor=white" alt="Qt 6.4+">
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#image-formats">Formats</a> ·
  <a href="#installation">Installation</a> ·
  <a href="#building-from-source">Building</a> ·
  <a href="#command-line">Command line</a> ·
  <a href="#license">License</a>
</p>

Revelio is a fast, memory-efficient image viewer for Windows, macOS and Linux, written in C++ with Qt 6.
It keeps images in memory at screen size and loads the full picture only when you zoom in.

## Features

**Browsing**

- Open files, folders, recent items, standard input (`revelio -`), drag and drop, or the command line
- Tabs, each with its own folder, filter and position; windows and tabs restore on start
- Open an image from an http or https address, after confirmation
- Natural ordering, with sorting by name, modified or created date, EXIF date taken, size, dimensions or type
- Filtering by name, extension, date, size, dimensions, shape and camera, with saved searches
- File list panel, favorites for images and folders, subfolders, and live pickup of folder changes
- Unreadable files are skipped while stepping through a folder

**Viewing**

- Fit to window, width or height; zoom at the pointer by scroll or pinch, optionally animated
- Rotate by quarter turns or any angle up to 45°, flip, or show the original, all without touching the file
- Thirds and grid guides, loupe, clipping highlights and region selection (Shift + drag)
- Animated GIF and WebP with frame stepping, loop modes and frame export; multi-page TIFF; SVG
- Slideshow with optional fade, side-by-side comparison, blend and pixel-difference overlays, contact sheets
- EXIF and IPTC metadata (XMP when Exiv2 is built with it), color profile, histogram (also of a region) and a pixel color inspector
  with RGB, hex, HSL and the nearest color name
- Show where a photo was taken on openstreetmap.org, after confirmation

**File management**

- Rename, copy, move, trash, copy to the clipboard, print (fit, fill or custom size), or save a copy
  with or without metadata
- Batch rename, copy, move, trash, convert, resize and rotate, with progress and cancel
- Undo for rename, move, copy, trash and conversions
- Resize for sharing, which strips all metadata including location
- Duplicate and similar-image finder that asks for review before removing anything

**Customization**

- Light and dark themes (Qt 6.8 or newer), accent color, configurable shortcuts and a command search
- Low-memory and power-saving modes, and a choice of which formats appear
- Settings export and import, and a portable mode (`--portable`, or a `revelio.portable` file next to the program)

## Image formats

Revelio reads everything Qt's image plugins support: JPEG, PNG, GIF, BMP, ICO and SVG, plus WebP, TIFF
and TGA with the Qt Image Formats add-on. For files Qt cannot read, it falls back to the following:

| Format | macOS | Windows | Linux |
|---|---|---|---|
| AVIF, JPEG XL | System codecs | System codecs, with the Microsoft Store extensions | libavif, libjxl, if present at build time |
| HEIC | System codecs | System codecs, with the Microsoft Store extensions | Not supported |
| OpenEXR | System | Not yet | OpenEXR, if present at build time |
| Camera RAW (CR2, NEF, ARW, DNG, ORF, RAF, RW2 and more) | Full system decode | System codec if installed, otherwise the embedded preview | Embedded JPEG preview |
| Photoshop (flattened), Radiance HDR | System | Built in | Built in |
| DDS | System | System codec, otherwise built in | Built in |
| JPEG 2000 | System | System codec if installed | Not supported |
| JPEG XR | Not yet | System codec | Not supported |

Unless the system decodes RAW itself, Revelio shows the full-size JPEG preview that nearly every camera
embeds; it does not develop RAW data. EXR and Radiance HDR images are tone mapped. Files in these
formats browse, sort, filter, convert and compare like any other. **Tools > Image Formats** lists what
a particular build can read.

## Installation

Each [GitHub release](https://github.com/pyprism/Revelio/releases) ships these packages:

| Platform | Packages | Architectures |
|---|---|---|
| Windows | Installer (`.exe`) | amd64, arm64 |
| macOS | Disk image (`.dmg`) | Apple silicon |
| Linux | `.deb`, `.rpm`, AppImage | amd64, arm64 |

The Windows, macOS and AppImage packages bundle Qt 6.10 or newer and do not read XMP metadata.
The `.deb` and `.rpm` packages use the distribution's Qt, so the theme setting is unavailable where
that Qt predates 6.8 (Ubuntu 24.04, for example).

### The `revelio` command

| Package | How the command gets on your PATH |
|---|---|
| `.deb`, `.rpm` | Installed as `/usr/bin/revelio`, with a manual page (`man revelio`) and bash, zsh and fish completions |
| AppImage | **Help > Install Command Line Tool** links `~/.local/bin/revelio` to the AppImage |
| macOS | **Revelio > Install Command Line Tool** links `/usr/local/bin/revelio` into the app, after asking for an administrator's password |
| Windows | The installer adds Revelio to the PATH for the current user (you can change this on its PATH page). Open a new terminal afterwards |

On macOS the link can also be made by hand:

```bash
sudo ln -sf /Applications/Revelio.app/Contents/Resources/revelio /usr/local/bin/revelio
```

On Windows, typing `revelio` runs `revelio.com`, a small command that starts Revelio and waits
for its help, messages and exit status, then returns once the window is open.

### Unsigned builds

Release packages, including the Linux ones, are not signed with a developer certificate.

- **macOS:** after copying the app to Applications, run
  `xattr -dr com.apple.quarantine /Applications/Revelio.app`
- **Windows:** if SmartScreen warns, choose **More info**, then **Run anyway**.

## Building from source

**Requirements**

- CMake 3.22 or newer and a C++17 compiler
- Qt 6.4 or newer with Widgets, SVG, Network and PrintSupport (plus DBus on Linux)
- Qt Image Formats for WebP, TIFF and TGA, and Qt Test for the test suite
- Optional on Linux: libavif and libjxl (found through pkg-config) and OpenEXR
- Optional: ccache and Ninja, used automatically when installed

Build and launch:

```bash
./run.sh [file or folder]
./run.sh --help
```

Run the tests:

```bash
ctest --test-dir build/Debug --output-on-failure
```

If Exiv2 is not installed, the first configure downloads a pinned release and builds it, which needs
network access. Revelio takes its version from the latest git tag (`v1.2.3`); later commits build
as `1.2.3-dev`.

| CMake option | Effect |
|---|---|
| `-DBUILD_TESTING=OFF` | Skip the tests |
| `-DREVELIO_WITH_AVIF=OFF`, `-DREVELIO_WITH_JXL=OFF`, `-DREVELIO_WITH_EXR=OFF` | Leave out the optional Linux decoders |
| `-DREVELIO_WITH_EXIV2=OFF` | Build without Exiv2 metadata support |
| `-DREVELIO_SYSTEM_EXIV2=OFF` | Always build the downloaded Exiv2, even when one is installed |
| `-DREVELIO_VERSION=1.2.3` | Set the version when building without git |

## Command line

```text
revelio [options] [file | folder | web address | -]...
```

| Argument | Opens |
|---|---|
| `photo.jpg` | The image, browsing the rest of its folder |
| `a.jpg b.jpg` | Only these images, in the order given |
| `~/Pictures` | The folder; several folders open in a tab each |
| `-` | One image read from standard input |
| `https://host/a.png` | A downloaded image, after confirmation (one address at a time) |

| Option | Description |
|---|---|
| `-f`, `--fullscreen` | Start in full screen |
| `-z`, `--zoom <level>` | Show every image at a percentage (`150` or `150%`), or `fit`, `width` or `height` |
| `-s`, `--slideshow` | Start a slideshow |
| `-t`, `--interval <seconds>` | Seconds per image, from 0.2; starts a slideshow |
| `--shuffle` | Start a slideshow in random order |
| `-r`, `--recursive` | Include subfolders |
| `--sort <field>` | `name`, `modified`, `created`, `captured`, `size`, `dimensions` or `type` |
| `--descending` | Sort from last to first |
| `-n`, `--new-window` | Open a new window even if Revelio is running |
| `--portable` | Keep settings in a `revelio-data` folder next to the program |
| `--no-preload` | Do not preload neighboring images |
| `-h`, `--help` | Show the options and examples |
| `-v`, `--version` | Show the version, the Qt version and the image decoders |
| `--list-formats` | List the file types this build can read |

Options apply to this run only; saved preferences do not change. With **Open new files in the
running window** turned on, files and options go to the window that is already open; an image
from standard input always opens its own window. The options of earlier versions (`--fit`,
`--slideshow-interval`, `--folder`) still work.

```bash
revelio -r -t 3 ~/Pictures                      # slideshow of a folder and its subfolders
revelio -z fit *.jpg                            # only these files, fitted to the window
curl -s https://example.com/a.png | revelio -   # an image from another program
```

Standard input and web addresses accept every format above except camera RAW. Messages go to
standard error, prefixed with `revelio:`. The exit status is 0 on success, 1 when nothing could
be opened, and 2 for a mistake in the options.

## Privacy

Revelio makes no network connections on its own. It contacts a server only when you open a web
address, and asks first. Showing a photo's location hands the coordinates to your web browser, also
after asking.

## Color management

Revelio converts images with an embedded ICC profile to sRGB for display and shows the profile name in
the information panel. **View > Aids > Apply Embedded Color Profiles** turns the conversion off to
show an image as stored. Saved copies keep a profile, converted to sRGB.

Revelio does not read the monitor's profile, and how the operating system maps sRGB output to a given
screen depends on the platform. HDR and wide-gamut display output are not supported.

## License

Copyright (C) 2026 Ashutosh Das

This program is free software; you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation; either version 2 of the License, or (at your option) any later version.
It is distributed WITHOUT ANY WARRANTY. See [LICENSE](LICENSE).
