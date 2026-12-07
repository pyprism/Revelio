// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QByteArray>
#include <QLatin1String>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <type_traits>

// One preference: where QSettings keeps it and what it is when never set. Every
// read goes to QSettings, so a value written anywhere (an import, another window, a
// test) is seen at once; a read costs a few microseconds.
template <typename T>
struct Setting
{
    static_assert(std::is_same_v<T, bool> || std::is_same_v<T, int> || std::is_same_v<T, double>
                      || std::is_same_v<T, QString> || std::is_same_v<T, QStringList>
                      || std::is_same_v<T, QByteArray>,
                  "a type QSettings stores");
    const char *key;
    T fallback;

    T value() const { return value(fallback); }
    // With a fallback that depends on the moment, such as the folder of the shown file.
    T value(const T &otherwise) const
    {
        const QVariant stored = QSettings().value(QLatin1String(key), QVariant::fromValue(otherwise));
        // The same conversions as QVariant's to...() functions: a list of one is
        // stored as a plain string, for one.
        if constexpr (std::is_same_v<T, bool>)
            return stored.toBool();
        else if constexpr (std::is_same_v<T, int>)
            return stored.toInt();
        else if constexpr (std::is_same_v<T, double>)
            return stored.toDouble();
        else if constexpr (std::is_same_v<T, QString>)
            return stored.toString();
        else if constexpr (std::is_same_v<T, QStringList>)
            return stored.toStringList();
        else
            return stored.toByteArray();
    }
    void set(const T &value) const { QSettings().setValue(QLatin1String(key), QVariant::fromValue(value)); }
    void reset() const { QSettings().remove(QLatin1String(key)); }
};

// The keys are stored in users' profiles and exported files: never rename one.
namespace Settings {
// Appearance
inline const Setting<int> theme{"view/theme", 0}; // 0 system, 1 light, 2 dark
inline const Setting<QString> accent{"view/accent", {}}; // empty: the system's
inline const Setting<int> background{"view/background", 0}; // ImageView::Background
inline const Setting<QString> backgroundColor{"view/backgroundColor", QStringLiteral("#404040")};
inline const Setting<int> border{"view/border", 0};

// Viewing
inline const Setting<bool> scrollPans{"view/scrollPans", false};
inline const Setting<bool> scrollBars{"view/scrollBars", true};
inline const Setting<bool> fade{"view/fade", true};
inline const Setting<bool> animatedZoom{"view/animatedZoom", false};
inline const Setting<bool> rememberZoom{"view/rememberZoom", false};
inline const Setting<int> fit{"view/fit", 1}; // ImageView::Fit::Window
inline const Setting<double> zoom{"view/zoom", 0.0};
inline const Setting<bool> colorManaged{"color/managed", true};
inline const Setting<int> animationLoop{"animation/loop", 0};

// Color vision: the correction found by tuning (ColorVision::Type, 0 to 1), and whether it
// is on.
inline const Setting<int> colorVisionType{"colorVision/type", 0};
inline const Setting<double> colorVisionAmount{"colorVision/amount", 0.75};
inline const Setting<bool> colorVisionOn{"colorVision/on", false};
inline const Setting<bool> colorVisionPatterns{"colorVision/patterns", false}; // a texture for each family of hues
inline const Setting<bool> colorVisionThumbnails{"colorVision/thumbnails", false}; // File List pictures too

// Slideshow
inline const Setting<int> slideshowInterval{"slideshow/interval", 5}; // seconds
inline const Setting<bool> slideshowFullScreen{"slideshow/fullScreen", true};
inline const Setting<bool> slideshowLoop{"slideshow/loop", true};
inline const Setting<bool> slideshowRandom{"slideshow/random", false};
inline const Setting<bool> slideshowFade{"slideshow/fade", false};
inline const Setting<bool> slideshowName{"slideshow/name", false};

// Browsing
inline const Setting<int> sortKey{"sort/key", 0}; // SortKey
inline const Setting<bool> sortDescending{"sort/descending", false};
inline const Setting<bool> recursive{"browse/recursive", false};
inline const Setting<bool> hidden{"browse/hidden", false};
inline const Setting<bool> wrap{"browse/wrap", true};
inline const Setting<QString> filter{"browse/filter", {}};
inline const Setting<QStringList> disabledFormats{"formats/disabled", {}};

// Files
inline const Setting<bool> confirmTrash{"confirm/trash", false};
inline const Setting<QString> editor{"external/editor", {}};
inline const Setting<bool> warnGps{"warn/gps", true};
inline const Setting<QString> lastFolder{"lastFolder", {}}; // read with a fallback
inline const Setting<QString> lastTarget{"lastTarget", {}}; // read with a fallback
inline const Setting<QStringList> recent{"recent", {}};
inline const Setting<QStringList> favorites{"favorites/items", {}};
inline const Setting<int> similarity{"tools/similarity", 6};
inline const Setting<int> printScale{"print/scale", 0};
inline const Setting<int> printPercent{"print/percent", 100};

// Memory
inline const Setting<int> cacheImages{"cache/images", 192}; // megabytes
inline const Setting<bool> preload{"cache/preload", true};
inline const Setting<bool> lowMemory{"memory/low", false};
inline const Setting<bool> powerSaving{"memory/power", false};

// Window and session
inline const Setting<bool> infoLine{"ui/infoLine", true};
// What the info line says; each part can be left out.
inline const Setting<bool> infoName{"ui/infoName", true};
inline const Setting<bool> infoDimensions{"ui/infoDimensions", true};
inline const Setting<bool> infoFileSize{"ui/infoFileSize", true};
inline const Setting<bool> infoPixel{"ui/infoPixel", true};
inline const Setting<bool> infoPosition{"ui/infoPosition", true};
inline const Setting<bool> infoZoom{"ui/infoZoom", true};
inline const Setting<bool> infoDetails{"ui/infoDetails", true}; // page, frame, tilt, selection, filters
inline const Setting<bool> pinControls{"ui/pinControls", false};
inline const Setting<bool> thumbnails{"ui/thumbnails", true}; // File List pictures
inline const Setting<bool> fileListGrid{"ui/fileListGrid", false};
inline const Setting<QStringList> recentCommands{"ui/recentCommands", {}};
inline const Setting<int> preferencesPage{"ui/preferencesPage", 0};
inline const Setting<QByteArray> geometry{"window/geometry", {}};
inline const Setting<QByteArray> windowState{"window/state", {}};
inline const Setting<QString> lastImage{"session/last", {}};
inline const Setting<bool> reopen{"session/reopen", false};
inline const Setting<bool> restoreTabs{"session/restoreTabs", false};
inline const Setting<bool> singleInstance{"session/singleInstance", false};
inline const Setting<bool> newWindowPerOpen{"session/newWindowPerOpen", false};
inline const Setting<QString> windows{"session/windows", {}}; // JSON
} // namespace Settings
