<p align="center">
  <img src=".github/assets/banner.png" alt="Revelio: a lightweight, cross-platform image viewer" width="100%">
</p>

<p align="center">
  <a href="https://github.com/pyprism/Revelio/releases/latest"><img src="https://img.shields.io/github/v/release/pyprism/Revelio?label=latest%20version" alt="Latest version"></a>
  <a href="https://github.com/pyprism/Revelio/releases"><img src="https://img.shields.io/github/downloads/pyprism/Revelio/total" alt="Downloads"></a>
  <a href="https://github.com/pyprism/Revelio/actions/workflows/tests.yml"><img src="https://github.com/pyprism/Revelio/actions/workflows/tests.yml/badge.svg" alt="Tests"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--2.0--or--later-blue" alt="License: GPL-2.0-or-later"></a>
</p>

<p align="center">
  <a href="#download">Download</a> ·
  <a href="#made-for-color-blind-eyes">Color vision</a> ·
  <a href="#why-revelio">Why Revelio</a> ·
  <a href="#quick-tour">Quick tour</a> ·
  <a href="#shortcuts-worth-learning">Shortcuts</a> ·
  <a href="#more-details">More details</a>
</p>

**Revelio is the image viewer that adjusts to your color vision.** About one man in twelve, and
one woman in two hundred, sees some colors as the same: red and green, or blue and yellow. A
one-minute test tunes Revelio to your eyes, and from then on it shows your pictures with those
colors pulled apart. It also names any color you point at, and can gray out everything except
one color family.

Underneath, it is a fast, free viewer for Windows, macOS and Linux that opens almost any picture,
from phone photos to camera RAW files, needs no account and sends nothing anywhere.

<table>
  <tr>
    <th width="33%">What most people see</th>
    <th width="33%">Green-blind vision, simulated</th>
    <th width="33%">Green-blind vision, with Revelio</th>
  </tr>
  <tr>
    <td><img src=".github/assets/colorvision-original.png" alt="A pie chart with red Apples, green Pears, brown Plums and yellow-green Limes, and a plate of colored dots: a pink shape among green dots."></td>
    <td><img src=".github/assets/colorvision-simulated.png" alt="The same chart and plate as a green-blind viewer sees them: Apples and Pears are the same olive, and the shape in the plate has vanished into gray dots."></td>
    <td><img src=".github/assets/colorvision-corrected.png" alt="The same chart and plate after Revelio's correction, as the green-blind viewer sees them: Apples are gray, Pears olive, and the shape stands out in blue."></td>
  </tr>
</table>

<sub>The middle and right columns simulate complete green blindness (deuteranopia) with the
Machado, Oliveira and Fernandes model, the same one Revelio uses. Most color-blind people see
more than this, and Revelio's test tunes the correction to how much.</sub>

## Download

<p align="center">
  <img src="icon/icon.png" alt="Revelio app icon" width="112">
</p>

<p align="center">
  <b>Revelio for your computer</b><br>
  Free and open source. Pick your system; the download starts right away.
</p>

| System | Download |
|---|---|
| **Windows 10 and 11** | <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-windows-amd64-setup.exe"><img src="https://img.shields.io/badge/Windows-Download_installer-0078D4?style=for-the-badge" alt="Download for Windows"></a> <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-windows-arm64-setup.exe"><img src="https://img.shields.io/badge/Windows_on_ARM-Installer-0078D4?style=for-the-badge" alt="Download for Windows on ARM"></a> |
| **macOS 14 or newer**<br>Apple silicon (M1 and later) | <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-macos-arm64.dmg"><img src="https://img.shields.io/badge/macOS-Download_disk_image-000000?style=for-the-badge&logo=apple&logoColor=white" alt="Download for macOS"></a> |
| **Linux**, any distribution | <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-linux-x86_64.AppImage"><img src="https://img.shields.io/badge/Linux-AppImage-E95420?style=for-the-badge&logo=linux&logoColor=white" alt="Download the AppImage"></a> <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-linux-aarch64.AppImage"><img src="https://img.shields.io/badge/ARM64-AppImage-E95420?style=for-the-badge" alt="Download the ARM64 AppImage"></a> |
| **Ubuntu, Debian** | <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-linux-amd64.deb"><img src="https://img.shields.io/badge/.deb-64--bit-A81D33?style=for-the-badge&logo=debian&logoColor=white" alt="Download the .deb package"></a> <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-linux-arm64.deb"><img src="https://img.shields.io/badge/.deb-ARM64-A81D33?style=for-the-badge" alt="Download the ARM64 .deb package"></a> |
| **Fedora** | <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-linux-amd64.rpm"><img src="https://img.shields.io/badge/.rpm-64--bit-3C6EB4?style=for-the-badge&logo=fedora&logoColor=white" alt="Download the .rpm package"></a> <a href="https://github.com/pyprism/Revelio/releases/latest/download/Revelio-linux-arm64.rpm"><img src="https://img.shields.io/badge/.rpm-ARM64-3C6EB4?style=for-the-badge" alt="Download the ARM64 .rpm package"></a> |

Not sure which one? Take the first button in your row; the ARM builds are for
ARM computers, such as laptops with a Snapdragon chip. Older versions and checksums are on the
[releases page](https://github.com/pyprism/Revelio/releases).

### Install in under a minute

- **Windows:** run the installer. Windows may warn that the app is unrecognized, because it is not
  signed with a paid certificate: choose **More info**, then **Run anyway**.
- **macOS:** open the disk image and drag Revelio to Applications. The app is not signed with an
  Apple certificate, so before the first launch, paste this into Terminal once:

  ```bash
  xattr -dr com.apple.quarantine /Applications/Revelio.app
  ```

- **Linux AppImage:** make it executable and run it; nothing to install.

  ```bash
  chmod +x Revelio-x86_64.AppImage && ./Revelio-x86_64.AppImage
  ```

- **Ubuntu or Debian:** `sudo apt install ./revelio_amd64.deb`
- **Fedora:** `sudo dnf install ./revelio.x86_64.rpm`

Then open any picture with Revelio, or drop a folder onto its window. To tune the colors, choose
**View › Color Vision › Tune for My Color Vision**.

## Made for color-blind eyes

Revelio gives color-blind viewers three main tools and some helpers. Use any of them alone or together.

### 1. Colors corrected for your eyes

Choose **View › Color Vision › Tune for My Color Vision**. Revelio shows four panels of colored
dots with shapes hidden in them.

<p align="center">
  <img src=".github/assets/colorvision-tuning.png" alt="The tuning window: four panels, A to D, each with three dot plates. Each panel shows the plates through a different correction, and you pick the one where the shapes are clearest." width="720">
</p>

0. Turn off anything that tints the screen first (night light, blue-light filter, True Tone), and use
   your normal brightness. If you already know your type from a test or an eye doctor, choose
   **I Know My Type** and skip the panels.
1. Pick the panel where the shapes stand out most. That tells Revelio which colors you confuse:
   red-weak (protan), green-weak (deutan) or blue-weak (tritan).
2. Pick the weakest panel where you can still see every shape. That sets the strength, so mild
   color blindness gets a gentle correction and colors stay as natural as possible.
3. Compare before and after on the picture you have open, adjust the strength if you like, and
   save.

From then on every picture you open is corrected, including animations, vector images, pasted
images and the Compare view. Press **D** to switch between corrected and original colors at any
time, and use **View › Color Vision › Correction Strength** to make it gentler or stronger.

### 2. Every color has a name

Point at any part of a picture and the info line names its color in plain words, such as "dark
red", "olive", "light blue" or "grayish red". Press **C** to copy the color, and Revelio tells you its
name as it copies. The names always describe the original colors, even while correction is on.

### 3. One color at a time

Point at a color and press **G**. Revelio keeps that color family, all the reds for example, and
turns everything else gray, so you can find every red berry, warning sign or chart line at a
glance. Press **G** again to see all colors, or pick a family from **View › Color Vision ›
Highlight Only**.

### Helpers

- **View › Color Vision › Show Patterns for Colors** gives each family of colors a texture of its
  own (red horizontal lines, orange vertical lines, and so on), so you can tell areas apart
  without their colors. Pictures at a small size get fine textures; zoom in for clearer ones.
- **View › Color Vision › Simulate Color Blindness** shows the picture as a red-weak, green-weak or
  blue-weak viewer sees it. With correction on, you see the corrected picture that way, which is a
  quick check of what the correction does. It is not saved and the info line says so.

### What it changes, and what it doesn't

- **Only the screen changes.** Saved files, copies, the histogram and the color readout keep the
  original colors.
- **It makes confusing colors easier to tell apart.** It cannot give you normal color vision, and
  the tuning is not a medical test.
- **It does not slow you down.** Revelio corrects the next pictures while it preloads them, so
  they still appear the moment you press a key.
- File List pictures stay uncorrected unless you turn on **Apply color correction to the pictures in
  the File List** in Preferences.
- It has not been tested with color-blind volunteers or against clinical plates. Treat it as a
  help, and tell us what works for you.

The correction is daltonization based on a published model of color vision deficiency (Machado,
Oliveira and Fernandes, 2009), with correction matrices checked against simulated viewers for all
three types.

## Why Revelio

**It sees colors your way.** Tuned correction, color names and one-color highlighting, described
[above](#made-for-color-blind-eyes).

**It is fast where you feel it.** Revelio decodes the next pictures while you look at the current
one, up to two ahead in the direction you are going (fewer when the image cache is small, none in low
memory mode), so pressing → shows the next photo instantly. Hold
the key down and every photo on the way still appears. Pictures open at screen size, and the full
resolution loads only when you zoom in, so even large photos open quickly and leave memory free.

**It stays light.** Memory use follows your screen, not your files. A low-memory mode and a
power-saving mode are one setting away for older machines and long flights.

**It opens nearly everything.** JPEG, PNG, GIF, WebP, TIFF, HEIC, AVIF, JPEG XL, camera RAW from
every major brand, Photoshop files, OpenEXR and more, including animated GIF and WebP and
multi-page TIFF. The full list is under [More details](#more-details).

**It keeps your photos private.** Revelio never connects to the internet on its own. Opening a web
address or a photo's location on a map asks you first.

**It organizes as well as it shows.** Rate photos with stars or reject them, in the standard XMP
form that other photo programs read; rename, move, copy and trash files with undo; rename,
convert and resize hundreds at once; find duplicates and similar shots; filter by name, date, size,
camera, shape or rating; keep favorites; browse several folders in tabs.

**It respects your keyboard.** Every command has a key you can change, and **Ctrl+K** (**⌘K** on a
Mac) finds any command by name.

## Quick tour

1. **Open pictures.** Double-click a photo, drag a file or folder onto the window, or press
   **Ctrl+O** (**⌘O**). Revelio shows the picture and lets you browse its whole folder.
2. **Browse.** Press **→** and **←**, or use the mouse's back and forward buttons. **Home** and
   **End** jump to the first and last picture; **X** picks one at random.
3. **Zoom.** Scroll or pinch to zoom where the pointer is, and drag to move around. **F** fits the
   picture to the window, **1** shows it at actual size, and a double-click goes full screen.
4. **Look closer.** **I** shows the photo's details (camera, lens, date, location), **M** a
   histogram, and **Shift+Z** a loupe that magnifies the pixels under the pointer. **C** copies the
   color under the pointer, with its name.
5. **Tidy up.** **F2** renames, **Delete** moves to the trash, and **Ctrl+Z** undoes either. Press
   **Ctrl+A** to select every file, then use **Tools › Selected Files** to rename, convert or resize them all.
   **Ctrl+]** turns a JPEG file for good without losing quality, and **Shift** + drag picks a part of
   a picture to copy (**Ctrl+C**) or save (**File › Save Selection As**).
6. **Show it off.** **F5** starts a slideshow, **F11** goes full screen, and **Esc** brings you back.

Lost? Press **?** to see every shortcut, or **Ctrl+K** to search for a command by name.

## Sort out a shoot

Go through the photos with **→** and give each one stars with **Ctrl+1** to **Ctrl+5**, or reject it
with **Alt+Delete** (**⌥⌫** on a Mac). **Ctrl+0** clears the rating, and **Ctrl+Z** undoes it. The
stars show in the info line, and when the File List has several photos selected, including the one
on screen, the key rates them all.

Then show only what you want with **Go › Filter and Search**: three stars or more, unrated, or
everything but the rejects. **Tools › Move Rejected Files to Trash** clears out the rest in one go,
and can be undone.

The rating is kept as standard XMP, where other photo programs look for it:

- **JPEG files** keep it inside the file, where Lightroom, Bridge, digiKam and Windows Explorer read
  it. Only the metadata changes: the picture data stays byte for byte the same, and the file keeps
  its modification date (and, on a Mac, its creation date and Finder tags), so sorting by date does
  not move it.
- **Every other file** (camera RAW, HEIC, PNG and the rest) keeps it in a small `.xmp` file beside
  it, named the way Lightroom and Bridge expect (`IMG_0042.xmp`). A sidecar that darktable made
  (`IMG_0042.CR2.xmp`) is read and kept up to date instead, and everything else a sidecar holds,
  such as edits, stays as it was. The sidecar moves, copies, goes to the trash and comes back with
  its photo.

Revelio refuses to change a file it does not fully understand, a read-only file, or a phone photo
whose extra pictures (depth maps, motion) could be disturbed, and says so.

## Shortcuts worth learning

On a Mac, use **⌘** wherever this table says **Ctrl**.

| Key | Does | Key | Does |
|---|---|---|---|
| **D** | Corrected or original colors | **G** | Show only the color under the pointer |
| **→** / **←** | Next / previous picture | **F** | Fit to window |
| **Home** / **End** | First / last picture | **1** | Actual size |
| **Space** | Play or pause an animation | **+** / **-** | Zoom in / out |
| **F11** | Full screen | **L** | Lock zoom and position while browsing |
| **F5** | Slideshow | **R** / **Shift+R** | Rotate right / left |
| **Ctrl+K** | Find any command | **I** | Photo details |
| **?** | All shortcuts | **B** | File list |
| **F2** | Rename | **C** | Copy the color under the pointer, with its name |
| **Delete** | Move to trash | **T** | Flip back to the previous picture |
| **Ctrl+Z** | Undo the last file change | **J** | Jump to a picture by number |
| **Ctrl+F** | Filter by name | **Ctrl+T** | New tab |
| **Ctrl+E** | Open in your chosen editor | **Ctrl+C** | Copy the picture, or the part selected |
| **Ctrl+1** … **Ctrl+5** | Rate one to five stars | **Ctrl+0** | Clear the rating |
| **Alt+Delete** | Reject | **Ctrl+]** / **Ctrl+[** | Turn a JPEG file, without losing quality |

Change any of them in **Preferences › Keyboard** (**Ctrl+,**).

## More details

<details>
<summary><b>Supported formats</b></summary>

Revelio reads everything Qt's image plugins support: JPEG, PNG, GIF, BMP, ICO and SVG, plus WebP,
TIFF and TGA. For other files it uses the following:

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

Unless the system decodes RAW itself, Revelio shows the full-size JPEG preview that nearly every
camera embeds; it does not develop RAW data. EXR and Radiance HDR images are tone mapped.
**Tools › Image Formats** lists what your copy can read.

</details>

<details>
<summary><b>Everything Revelio does</b></summary>

**Browsing:** files, folders, recent items, standard input, drag and drop, web addresses (after
asking); tabs, each with its own folder and filter, restored on start; natural ordering and sorting
by name, date modified, created or taken, size, dimensions or type; filters by name, extension,
date, size, dimensions, shape and camera, with saved searches; file list with thumbnails;
favorites; subfolders; folders that update as files change; unreadable files skipped.

**Viewing:** fit to window, width or height; zoom at the pointer by scroll or pinch; rotate by
quarter turns or any angle, flip, or show the original, without touching the file; guides, loupe,
clipping highlights and region selection (Shift + drag); animations with frame stepping, loop
modes and frame export; multi-page TIFF; slideshow with fade; side-by-side comparison, blend and
difference overlays; contact sheets; EXIF, IPTC and XMP metadata, color profile, histogram and a
pixel inspector with hex, RGB, HSL and a color name; photo location on openstreetmap.org (after
asking).

**Color vision:** a correction tuned to red-weak, green-weak or blue-weak vision and its strength,
color names in plain words, and a highlight that keeps one color family.

**Rating:** one to five stars and rejects, in JPEG files as XMP and beside other files in `.xmp`
sidecars; a filter by rating; rejected files to the trash in one step; undo.

**Files:** rename, copy, move, trash, print, save a copy or a selected part with or without
metadata; turn JPEG files by their orientation tag, without saving the picture again; batch rename,
copy, move, trash, convert, resize and rotate, with progress and cancel; undo; resize for sharing,
which removes all metadata including location; duplicate and similar-image finder that asks before
removing anything.

**Customization:** light and dark themes, accent color, changeable shortcuts and a command search;
low-memory and power-saving modes; which formats appear; settings export and import; a portable
mode (`--portable`, or a `revelio.portable` file next to the program).

</details>

<details>
<summary><b>Command line</b></summary>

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
| `-t`, `--interval <seconds>` | Seconds per image, from 0.2 (Preferences go from 1 second); starts a slideshow |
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
running window** turned on, files and options go to the window that is already open.

```bash
revelio -r -t 3 ~/Pictures                      # slideshow of a folder and its subfolders
revelio -z fit *.jpg                            # only these files, fitted to the window
curl -s https://example.com/a.png | revelio -   # an image from another program
```

Messages go to standard error, prefixed with `revelio:`. The exit status is 0 on success, 1 when
nothing could be opened, and 2 for a mistake in the options.

**Getting the `revelio` command:**

| Package | How |
|---|---|
| `.deb`, `.rpm` | Installed as `/usr/bin/revelio`, with a manual page and bash, zsh and fish completions |
| AppImage | **Help › Install Command Line Tool** links `~/.local/bin/revelio` to the AppImage |
| macOS | **Revelio › Install Command Line Tool**, or `sudo ln -sf /Applications/Revelio.app/Contents/Resources/revelio /usr/local/bin/revelio` |
| Windows | The installer can add Revelio to your PATH (an option on its page, off by default); open a new terminal afterwards |

</details>

<details>
<summary><b>Color management and privacy</b></summary>

Revelio converts images with an embedded color profile to sRGB for display and names the profile in
the information panel. **Image › Apply Embedded Color Profiles** turns the conversion off to show
an image as stored. Saved copies keep a profile, converted to sRGB. Revelio does not read the
monitor's profile, and HDR and wide-gamut output are not supported.

Revelio makes no network connections on its own. It contacts a server only when you open a web
address, or choose **Help › Check for Updates**, and asks first. The update check asks GitHub for the
latest release of the project, sends nothing else, and opens the download page in your browser. Showing a photo's location hands the coordinates to your web browser,
also after asking.

</details>

<details>
<summary><b>Building from source</b></summary>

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

If Exiv2 is not installed, the first configure downloads a pinned release and builds it, which
needs network access. Revelio takes its version from the latest git tag (`v1.2.3`); later commits
build as `1.2.3-dev`.

| CMake option | Effect |
|---|---|
| `-DBUILD_TESTING=OFF` | Skip the tests |
| `-DREVELIO_WITH_AVIF=OFF`, `-DREVELIO_WITH_JXL=OFF`, `-DREVELIO_WITH_EXR=OFF` | Leave out the optional Linux decoders |
| `-DREVELIO_WITH_EXIV2=OFF` | Build without Exiv2 metadata support |
| `-DREVELIO_SYSTEM_EXIV2=OFF` | Always build the downloaded Exiv2, even when one is installed |
| `-DREVELIO_VERSION=1.2.3` | Set the version when building without git |

The Windows, macOS and AppImage releases bundle a recent Qt. The `.deb` and `.rpm` packages use the
distribution's Qt, so the theme setting is unavailable where that Qt predates 6.8 (Ubuntu 24.04,
for example).

</details>

## Credits

- [wasi0013](https://github.com/wasi0013): the application icon and the overhaul of the interface design.

## License

Revelio is free software; you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation; either version 2 of the
License, or (at your option) any later version. It is distributed WITHOUT ANY WARRANTY. See
[LICENSE](LICENSE).
