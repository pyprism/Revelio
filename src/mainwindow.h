// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "colorvision.h"
#include "commandline.h"
#include "filewatcher.h"
#include "imagefilter.h"
#include "imageloader.h"
#include "imagepipeline.h"
#include "imageview.h"
#include "playlist.h"

#include <QCache>
#include <QDateTime>
#include <QPixmap>
#include <QMainWindow>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <functional>
#include <optional>
#include <QPointer>
#include <QUrl>
#include <memory>

class BusyLine;
class CommandPalette;
class DropZone;
class ControlBar;
class HistogramWidget;
class ShortcutSheet;
class StartScreen;
class Toast;
class QAction;
class QDockWidget;
class QFileOpenEvent;
class QJsonObject;
class QLabel;
class QListWidgetItem;
class QNetworkAccessManager;
class QNetworkReply;
class QTabBar;
class QTemporaryDir;
class QListWidget;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;

// The color under the cursor, as a small rounded square in the info line.
class Swatch : public QWidget
{
    Q_OBJECT
public:
    explicit Swatch(QWidget *parent = nullptr);
    void setColor(const QColor &color);
    QColor color() const { return m_color; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QColor m_color;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    // What the File List thumbnails may take, in KiB; follows the image cache setting.
    int thumbnailCacheLimitKiB() const { return m_thumbs.maxCost(); }

    // The window that files from outside (another instance, "Open With")
    // belong to: the last one used that is still visible.
    static MainWindow *target();
    // For a moment after launch the start screen stays away: a file the system opens with the
    // program (macOS) arrives after the window is up, and the start screen would flash first.
    void holdStartScreen(std::chrono::milliseconds time);
    // A file the system asks to open (macOS "Open With"): collected for a moment, then opened.
    bool handleFileOpen(QFileOpenEvent *event);
    static QList<MainWindow *> all(); // most recently used first
    // Sets the color vision display from the settings, for every window (and for decodes
    // started before any window exists).
    static void applyColorVision();
    static void openFromOutside(const CommandLine::Request &request);
    static void openExternally(const QStringList &paths); // files, folders and web addresses
    ~MainWindow() override;

    // A single file browses its folder; several files browse only themselves.
    void open(const QStringList &paths);
    // What was asked for on the command line or from outside: its options, then the
    // image from standard input, the files given together, and each folder in a tab.
    void openRequest(const CommandLine::Request &request);
    void startSlideshow(std::chrono::milliseconds interval = {}); // zero: the saved interval
    void stopSlideshow();
    // Command-line options apply to one run, so they are not remembered.
    void setRecursive(bool recursive, bool remember = true);
    void setSort(SortKey key, bool remember = true);
    void setDescending(bool descending, bool remember = true);
    void setZoomPercent(double percent);
    void fitForThisRun(); // fit to the window, leaving the saved view setting alone
    // How every image of this run is shown (zoomPercent > 0: that zoom), not saved.
    void setViewForThisRun(ImageView::Fit fit, double zoomPercent = 0.0);
    void setPreload(bool preload) { m_pipeline.setPreload(preload); }
    bool inSlideshow() const { return m_inSlideshow; }
    void enterFullScreen();
    // A set of images that is not a folder, for example favorites.
    // `current`: the file to show first, if it is among them.
    void openCollection(const QStringList &files, const QString &title, const QString &current = {});
    // Tabs: each one is a saved view (folder or file list, filter, current image) of
    // this window. Only the current tab has an image in memory.
    void newTab(const QStringList &paths = {});
    void closeTab(int index);
    int tabCount() const;
    int currentTab() const { return m_currentTab; }
    // Windows and tabs as they are now, for "restore on start". Written a moment after
    // the last change, or at once with saveSessionNow().
    static void saveSessionNow();
    // Reopens the windows and tabs saved earlier; this window becomes the first one.
    bool restoreSession();
    // Downloads an image from an http or https address and shows it. Nothing is sent
    // unless the user agrees (askFirst). The file is kept in a temporary folder.
    void openUrl(const QUrl &url, bool askFirst = true);
    static QList<MainWindow *> openWindows();
    // A short message on the image, seen in full screen too. `milliseconds` 0: the usual
    // moment; longer for messages that describe something still going on.
    void notify(const QString &text, int milliseconds = 0);
    void clearNotice(); // the work a message described is done
    // One step of "Undo" for a file operation.
    struct UndoStep
    {
        QString text;
        std::function<QString()> undo; // returns an error, or an empty string
        // Steps of one group in a row are one step, undone to before the first: rating
        // the same file again and again is undone at once.
        QString group;
    };

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    QString pixelReadoutTip() const;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QAction *command(QMenu *menu, const QString &id, const QString &text,
                     const QList<QKeySequence> &shortcuts, std::function<void()> handler = {});
    // The action with this id (its object name); it must exist.
    QAction *action(const QString &id) const;
    // The same for an id that may not exist in this build or on this platform, or that
    // was stored by an older version.
    QAction *findAction(const QString &id) const { return m_actions.value(id); }
    void createPanels();
    void createActions();
    struct TabState
    {
        QStringList files;      // for a list that is not a folder
        QString current;
        QString directory;
        QString nameFilter;
        ImageFilter imageFilter;
    };
    void createTabs();
    void createTabActions(QMenu *file, QMenu *go);
    TabState captureTab() const;
    void applyTab(const TabState &state);
    void switchToTab(int index);
    void updateTabTitle();
    void updateTabBar();
    static void scheduleSessionSave(bool cancel = false);
    void restoreTabs(const QJsonObject &window);
    void downloadFinished(QNetworkReply *reply, const QUrl &url);
    // The interface around the image: controls, messages, start screen, palette.
    void createChrome();
    void arrangeMenus(); // the menu bar, grouped by what each command is about
    void createPanelChrome(); // panel headers, File List thumbnails
    void updateChrome();
    void openShortcutSheet();
    void focusPane(int step); // F6: the image, then each open panel, then the tabs
    void escape();            // Esc closes the topmost thing
    // The Information panel: its sections, the search over them, a row's action.
    void fillInformation(const MetadataRows &rows);
    void loadInformation();
    void filterInformation(const QString &text);
    void activateProperty(QTreeWidgetItem *item);
    // File List thumbnails, made for the rows in sight.
    void requestThumbnails();
    void requestThumbnail(QListWidgetItem *item, int row);
    // The pixel under the pointer: shown in the info line, copied in the format asked
    // (-1: C, the next format when pressed again soon at the same pixel).
    void showPixel(const QPoint &at, const QColor &color, const QString &name);
    void showPixel(const QPoint &at, const QColor &color); // named here
    void copyPixel(int format);
    void copyColorText(int format); // the color last read, without reading the file
    void installCommandLineTool();
    void checkForUpdates();
    void createViewExtras(QMenu *view, QMenu *animation);
    // Color vision (mainwindow_colorvision.cpp).
    void createColorVisionMenu(QMenu *view);
    static ColorVision::Display colorVisionDisplay(); // from the settings
    void syncColorVisionActions();
    void setHighlight(ColorVision::Hue hue);
    void tuneColorVision();
    QString keyOf(const QString &id) const;
    void createBrowseExtras(QMenu *file, QMenu *edit, QMenu *view, QMenu *go, QMenu *favorites,
                            QMenu *tools);
    void createBatchExtras(QMenu *file, QMenu *edit, QMenu *tools);
    void refreshFileList();
    QStringList selectedPaths() const;     // the list's selection, or the shown file
    void editFilter();
    void fillFavoritesMenu();
    void addFavorite(const QString &path);
    void exportSettings();
    void importSettings();
    void showFormats();
    void applyMemoryMode();
    void pushUndo(const QString &text, std::function<QString()> undo, const QString &group = {});
    // Ratings, turning files and saving a selection (mainwindow_edit.cpp).
    void createEditExtras(QMenu *file, QMenu *edit, QMenu *view, QMenu *tools);
    // The files a command for "this picture" acts on: the File List's selection when the
    // shown file is part of it, otherwise the shown file alone. A selection left behind
    // while browsing is never acted on by surprise.
    QStringList shownOrSelected() const;
    void rate(int rating);
    void readShownRating();
    void rotateFiles(int turns);
    void trashRejected();
    void saveSelection();
    // Files changed in place by Revelio: cached pictures and facts are made again.
    void filesEdited(const QStringList &paths);
    void undoFileOperation();
    void editExternally();
    void batchRename();
    void batchCopyMove(bool move);
    // These files, or else the selected ones; `question` asks before they go.
    void batchDelete(const QStringList &given = {}, const QString &question = {});
    void batchConvert();
    void shareResized();
    void compareOverlay();
    void compareEdited();
    void toggleLastImage();
    void contactSheetOfSelection();
    void copyFileToClipboard();
    void saveAllFrames();
    void frameContactSheet();
    Q_INVOKABLE void applySettings(); // invokable: tests apply settings as Preferences does

    void scan(const QString &directory, const QString &current);
    void rescan();
    void resort(bool remember = true);
    void cancelPendingWork();
    void watchShownFile();
    void reloadShownFile();
    void watch(const QString &directory);
    void showCurrent();
    void showEmpty(const QString &message = QString());
    void imageLoaded(const LoadResult &result);
    // Next, Previous, First, Last or Random, skipping unreadable files on the way.
    void step(void (Playlist::*move)());
    QString statusText() const;
    // Zoom, frame or selection changed: only the words that describe them. Everything
    // else follows a change of image (updateStatus).
    void updateViewStatus();
    void updateStatus();
    void updateHistogram();
    void releaseMemory();

    void openFileDialog();
    void openFolderDialog();
    void addRecent(const QString &path);
    void fillRecentMenu(QMenu *menu);
    // The shown picture at full resolution as shown (turned, flipped); only `region`
    // of it, in the picture's own pixels, if one is given.
    void withFullImage(std::function<void(const QImage &)> use, const QRect &region = {});
    void renameFile();
    void copyOrMove(bool move);
    void removeFile(bool permanently);
    // Stops the slideshow and rescans while a dialog or file operation is
    // under way, so that what the user chose cannot change underneath.
    std::function<void()> holdStill();
    bool canActOnShownImage() const;
    bool shownFileIsOnScreen() const;
    bool canActOnShownFile(); // as above, and says so when it must wait
    // Runs a file operation off the interface thread. Only one at a time.
    void runFileOperation(std::function<QString()> work, std::function<void(const QString &)> done);
    void forgetFile(const QString &path);
    void saveCopy(const QRect &region = {});
    void findCommand();
    void openMap();
    void showMap(const std::optional<std::pair<double, double>> &position);
    void print();
    void slideshowStep();
    void findDuplicates(bool similar);
    void compare();
    void toggleFullScreen();
    void preferences();
    void about();

    ImageView *m_view;
    QLabel *m_status;
    QLabel *m_pixel;
    QDockWidget *m_metadataDock = nullptr;
    QDockWidget *m_histogramDock = nullptr;
    QTreeWidget *m_metadata = nullptr;
    HistogramWidget *m_histogram = nullptr;

    // Separate threads, so that a long job of one kind does not hold up another.
    QThreadPool m_scanPool;   // folder scans and sorting
    QThreadPool m_decodePool; // full-resolution decodes
    QThreadPool m_toolPool;   // duplicate search
    QThreadPool m_filePool;   // trash, rename, copy, move
    std::atomic_bool m_cancelTools{false};
    bool m_fileBusy = false;
    quint64 m_scanGeneration = 0;
    quint64 m_sortGeneration = 0;
    bool m_scanPending = false;
    QTimer m_reloadTimer;
    QDateTime m_shownModified;
    qint64 m_shownSize = -1;
    Playlist m_playlist;
    ScanOptions m_options;
    QString m_directory; // folder being browsed; empty for an explicit file list
    QString m_shownPath;
    int m_shownRating = 0; // of m_shownPath, as last read or written
    ImagePipeline m_pipeline{m_view, &m_playlist, [this] { return m_shownPath; }};
    // The shown picture, until the Information panel has asked for its properties.
    std::optional<LoadResult> m_informationSource;
    bool m_fitForThisRun = false; // until a fit mode is chosen by hand
    // A slideshow asked for before the images are known; it starts once they are.
    std::optional<std::chrono::milliseconds> m_slideshowWhenReady;
    std::optional<std::chrono::milliseconds> m_slideshowAfterDownload; // --slideshow with a web address
    void startSlideshowWhenReady();
    // Finder sends one "open" event per file; those arriving together open together.
    QStringList m_openedFromOutside;
    bool m_gathering = false; // the files being opened are an Explorer selection still arriving
    QTimer m_openFromOutsideTimer;
    FileWatcher *m_watcher;
    QDateTime m_watchedFolderModified; // of the folder whose watch was last asked for
    QTimer m_rescanTimer;

    QTimer m_slideshow;
    bool m_slideshowEnteredFullScreen = false;
    QDockWidget *m_fileListDock = nullptr;
    QListWidget *m_fileList = nullptr;
    QStringList m_listed;           // what the file list currently shows
    bool m_updatingList = false;
    ImageFilter m_imageFilter;
    int m_stepDirection = 0;        // direction of the last Next/Previous, for skipping
    bool m_inSlideshow = false;     // from startSlideshow() to stopSlideshow(), paused or not
    bool m_pausedForPower = false;  // an animation paused while in the background
    int m_skipped = 0;
    QString m_selectAfterScan;
    QString m_previousPath;         // the image shown before this one
    QMenu *m_favoritesMenu = nullptr;
    QList<UndoStep> m_undo;
    QAction *m_undoAction = nullptr;
    QString m_lastDecodeError;
    QTabBar *m_tabBar = nullptr;
    QList<TabState> m_tabStates;    // one per tab; the current one is stale (live in members)
    int m_currentTab = 0;
    bool m_switchingTabs = false;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_download;
    QPointer<QNetworkReply> m_updateCheck;
    std::unique_ptr<QTemporaryDir> m_downloads;
    bool m_lowMemory = false;
    bool m_powerSaving = false;
    // A short cross-fade from one image to the next, unless saving power or memory.
    bool browsingFade() const;

    QList<QAction *> m_commands; // configurable shortcuts
    QHash<QString, QAction *> m_actions; // every named action, by its id (createActions)
    QList<QAction *> m_sortActions;
    QAction *m_recursiveAction = nullptr;
    QAction *m_descendingAction = nullptr;
    ControlBar *m_controls = nullptr;
    Toast *m_toast = nullptr;
    StartScreen *m_start = nullptr;
    bool m_startHeld = false;
    CommandPalette *m_palette = nullptr;
    ShortcutSheet *m_sheet = nullptr;
    QLabel *m_fileInfo = nullptr;
    BusyLine *m_busy = nullptr;
    DropZone *m_dropZone = nullptr;
    QWidget *m_pixelReadout = nullptr; // swatch and m_pixel
    Swatch *m_swatch = nullptr;
    QPoint m_pixelAt;
    QColor m_pixelColor;
    QString m_pixelPath;
    int m_pixelFormat = 0;
    qint64 m_pixelCopiedAt = 0;
    // File List thumbnails: made on a thread of their own, the recent ones kept.
    QThreadPool m_thumbPool;
    // Cost in KiB: 64 MiB holds about 450 thumbnails of 192 x 192.
    struct Thumbnail
    {
        QPixmap pixmap; // null: the file gave no picture
        qint64 modified;
        qint64 size;
        quint64 look; // the color correction it was made under; 0: none
    };
    QCache<QString, Thumbnail> m_thumbs{64 * 1024};
    bool m_thumbnailsOn = true;
    QString m_sizePath;          // the file whose size is in m_shownFileSize
    qint64 m_shownFileSize = 0;
    QSet<QString> m_thumbsPending;
    bool m_thumbFullPass = true; // the list was rebuilt: any row may hold a picture
    int m_thumbFirst = 0, m_thumbLast = 0; // rows that were in range at the last request
    QTimer m_thumbTimer;
    void setFileListGrid(bool grid);
    QAction *m_shuffle = nullptr;
    QAction *m_correctColors = nullptr;
    QAction *m_highlightUnderPointer = nullptr;
    QList<QAction *> m_strengthActions;
    QAction *m_strengthCustom = nullptr;
    QList<QAction *> m_highlightActions;
    QList<QAction *> m_simulateActions; // none, protan, deutan, tritan
    QAction *m_patternsAction = nullptr;
};
