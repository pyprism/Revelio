# Third-party software

Release packages for Windows, macOS and AppImage include the following libraries.
The deb and rpm packages use the libraries provided by the distribution instead.

| Library | License | Source |
|---|---|---|
| Qt 6 (Core, Gui, Widgets, Svg, Network, PrintSupport, DBus, plugins) | LGPL-3.0 | https://download.qt.io/archive/qt/ |
| Image codecs bundled inside Qt (libjpeg, libpng, libtiff, libwebp, zlib and others) | their own permissive licenses | https://doc.qt.io/qt-6/licenses-used-in-qt.html |
| Exiv2 0.28.9 | GPL-2.0-or-later | https://github.com/Exiv2/exiv2/tree/v0.28.9 |
| libavif and its AV1 decoder (AppImage, if present at build time) | BSD-2-Clause (decoders: BSD-2-Clause, Apache-2.0) | https://github.com/AOMediaCodec/libavif |
| libjxl (AppImage, if present at build time) | BSD-3-Clause | https://github.com/libjxl/libjxl |
| OpenEXR and Imath (AppImage, if present at build time) | BSD-3-Clause | https://github.com/AcademySoftwareFoundation/openexr |

| Microsoft Visual C++ runtime (Windows installer only) | Microsoft redistributable terms | https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist |

AppImage packages also contain system libraries from the build machine; they are listed at the
end of the copy of this file inside the AppImage.

The macOS and Windows packages read AVIF, JPEG XL, OpenEXR, RAW and other formats with the codecs of the
operating system (ImageIO, Windows Imaging Component) and bundle nothing for them.

Qt is linked dynamically, so you may replace the bundled Qt libraries with your own build.
The LGPL-3.0 and GPL-3.0 texts are in the `licenses` folder.
