// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "mainwindow.h"
#include "ratings.h"
#include "settings.h"

#include "clitool.h"
#include "dialogs.h"
#include "extraformats.h"
#include "fileops.h"
#include "metadata.h"
#include "tools.h"
#include "ui/canvasmarks.h"
#include "ui/controlbar.h"
#include "ui/overlay.h"
#include "ui/theme.h"

#include <climits>
#include <utility>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QHeaderView>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QList>
#include <QPair>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QMessageBox>
#include <QMimeData>
#include <QPageSetupDialog>
#include <QPixmapCache>
#include <QPushButton>
#include <QPrintDialog>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QStyle>
#include <QStyleHints>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QUrl>

#include <memory>

#if defined(Q_OS_MACOS)
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

namespace {

// Hands the files the system asks to open to the window they belong to.
class OutsideOpenFilter : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() != QEvent::FileOpen)
            return false;
        MainWindow *window = MainWindow::target();
        return window && window->handleFileOpen(static_cast<QFileOpenEvent *>(event));
    }
};
constexpr int kMaximumRecent = 10;

QList<MainWindow *> &windows() // most recently used first
{
    static QList<MainWindow *> list;
    return list;
}

void trimHeap()
{
#if defined(Q_OS_MACOS)
    malloc_zone_pressure_relief(nullptr, 0);
#elif defined(__GLIBC__)
    malloc_trim(0);
#endif
}
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_view(new ImageView)
    , m_status(new QLabel)
    , m_pixel(new QLabel)
    , m_watcher(new FileWatcher(this))
{
    windows().append(this);
    setWindowTitle(QStringLiteral("Revelio"));
    createTabs();
    setAcceptDrops(true);
    m_status->setObjectName(QStringLiteral("status"));
    m_pixel->setObjectName("pixel");
    statusBar()->addWidget(m_pixel);
    statusBar()->addPermanentWidget(m_status);
    for (QThreadPool *pool : {&m_scanPool, &m_decodePool, &m_toolPool, &m_filePool})
        pool->setMaxThreadCount(1);

    m_options.key = SortKey(qBound(0, Settings::sortKey.value(), 6));
    m_options.descending = Settings::sortDescending.value();
    m_options.recursive = Settings::recursive.value();
    m_options.hidden = Settings::hidden.value();
    m_playlist.setWraps(Settings::wrap.value());

    createPanels();
    createActions();
    createChrome();
    m_view->setAccessibleName(tr("Image"));
    m_metadata->setAccessibleName(tr("Image properties"));
    applySettings();
    {
        const int fit = qBound(0, Settings::fit.value(), 3);
        m_view->setDefaultView(ImageView::Fit(fit), Settings::zoom.value());
    }
    resize(900, 600);
    restoreGeometry(Settings::geometry.value());
    restoreState(Settings::windowState.value());

    connect(&m_pipeline, &ImagePipeline::shown, this, &MainWindow::imageLoaded);
    connect(&m_pipeline, &ImagePipeline::sharpened, this, [this] {
        if (m_busy)
            m_busy->stop();
        updateHistogram();
    });
    connect(&m_pipeline, &ImagePipeline::metadataLoaded, this,
            [this](const QString &path, const MetadataRows &rows) {
                if (path == m_shownPath)
                    fillInformation(rows);
            });
    connect(m_view, &ImageView::zoomChanged, this, &MainWindow::updateViewStatus);
    connect(m_view, &ImageView::frameChanged, this, &MainWindow::updateViewStatus);
    connect(m_view, &ImageView::selectionChanged, this, [this] {
        updateViewStatus();
        updateHistogram();
    });
    connect(m_view, &ImageView::doubleClicked, this, &MainWindow::toggleFullScreen);
    connect(m_view, &ImageView::pixelHovered, this, [this](const QPoint &at, const QColor &color) {
        // Off the image the last pixel stays, so it can still be read and copied.
        if (color.isValid())
            showPixel(at, color);
    });

    m_rescanTimer.setSingleShot(true);
    m_rescanTimer.setInterval(300);
    connect(&m_rescanTimer, &QTimer::timeout, this, &MainWindow::rescan);
    connect(m_watcher, &FileWatcher::folderChanged, this, [this] { m_rescanTimer.start(); });
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(300); // let the writer finish
    connect(&m_reloadTimer, &QTimer::timeout, this, &MainWindow::reloadShownFile);
    connect(m_watcher, &FileWatcher::fileChanged, this, [this] { m_reloadTimer.start(); });
    // A change made while a watch was being set up is not reported: look for one.
    connect(m_watcher, &FileWatcher::foldersWatched, this, [this](const QStringList &folders) {
        if (folders == QStringList{m_directory}
            && QFileInfo(m_directory).lastModified() != m_watchedFolderModified)
            m_rescanTimer.start();
    });
    connect(m_watcher, &FileWatcher::fileWatched, this, [this](const QString &path) {
        const QFileInfo info(path);
        if (path == m_shownPath && (info.lastModified() != m_shownModified || info.size() != m_shownSize))
            m_reloadTimer.start();
    });
    connect(&m_slideshow, &QTimer::timeout, this, &MainWindow::slideshowStep);
    m_openFromOutsideTimer.setSingleShot(true);
    m_openFromOutsideTimer.setInterval(150);
    connect(&m_openFromOutsideTimer, &QTimer::timeout, this, [this] {
        CommandLine::Request request;
        request.paths = std::exchange(m_openedFromOutside, {});
        if (Settings::newWindowPerOpen.value()) { // each Finder open gets a window of its own
            auto *window = new MainWindow;
            window->setAttribute(Qt::WA_DeleteOnClose);
            window->show();
            window->openRequest(request);
            return;
        }
        openRequest(request);
    });
    m_view->installEventFilter(this); // the mouse over the image brings up the controls
    // macOS "Open With": one filter for the application, not one for each window.
    static OutsideOpenFilter *const outsideOpen = [] {
        auto *filter = new OutsideOpenFilter(qApp);
        qApp->installEventFilter(filter);
        return filter;
    }();
    Q_UNUSED(outsideOpen)
#ifndef QT_NO_DEBUG
    // Every named action is in the registry, or lookups by id would miss it.
    for (const QAction *action : findChildren<QAction *>()) {
        if (!action->objectName().isEmpty() && !action->objectName().startsWith(QLatin1String("_q_"))
            && m_actions.value(action->objectName()) != action)
            qWarning("unregistered action %s", qPrintable(action->objectName()));
    }
#endif
}

MainWindow::~MainWindow()
{
    windows().removeAll(this);
    // Panels closing as the window goes would update overlays already deleted.
    if (m_metadataDock)
        disconnect(m_metadataDock, nullptr, this, nullptr);
    m_controls = nullptr;
    m_cancelTools = true;
    for (QThreadPool *pool : {&m_scanPool, &m_decodePool, &m_toolPool, &m_filePool, &m_thumbPool}) {
        pool->clear();
        pool->waitForDone();
    }
    m_filePool.waitForDone(); // never abandon a copy or move half way
}

QList<MainWindow *> MainWindow::openWindows()
{
    return windows();
}

QList<MainWindow *> MainWindow::all()
{
    return windows();
}

MainWindow *MainWindow::target()
{
    for (MainWindow *window : std::as_const(windows())) {
        if (window->isVisible())
            return window;
    }
    return windows().isEmpty() ? nullptr : windows().first();
}

//  setup

void MainWindow::createPanels()
{
    auto dock = [this](const QString &name, const QString &title, QWidget *content,
                       Qt::DockWidgetArea area) {
        auto *widget = new QDockWidget(title, this);
        widget->setObjectName(name);
        widget->setWidget(content);
        addDockWidget(area, widget);
        widget->hide();
        return widget;
    };

    m_metadata = new QTreeWidget;
    m_metadata->setColumnCount(2);
    m_metadata->setHeaderLabels({tr("Property"), tr("Value")});
    // Sections (File, Image, Camera, Location, All Metadata) with the rows below them.
    m_metadata->setRootIsDecorated(true);
    m_metadata->setIndentation(12);
    m_metadata->setTextElideMode(Qt::ElideMiddle); // a folder keeps its start and its end
    m_metadata->setHeaderHidden(true);
    m_metadata->setFocusPolicy(Qt::NoFocus); // arrow keys stay with navigation
    m_metadata->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_metadata->setToolTip(tr("Double-click or press Enter to copy a value"));
    connect(m_metadata, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) { activateProperty(item); });
    auto *panel = new QWidget;
    auto *search = new QLineEdit;
    search->setPlaceholderText(tr("Search properties"));
    search->setAccessibleName(tr("Search properties"));
    search->setClearButtonEnabled(true);
    search->setFocusPolicy(Qt::ClickFocus);
    connect(search, &QLineEdit::textChanged, this, &MainWindow::filterInformation);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(search);
    layout->addWidget(m_metadata);
    m_metadataDock = dock(QStringLiteral("metadata"), tr("Image Information"), panel,
                          Qt::RightDockWidgetArea);

    m_histogram = new HistogramWidget;
    m_histogramDock = dock(QStringLiteral("histogram"), tr("Histogram"), m_histogram,
                           Qt::RightDockWidgetArea);
    connect(m_histogramDock, &QDockWidget::visibilityChanged, this, [this] { updateHistogram(); });

}

QAction *MainWindow::action(const QString &id) const
{
    QAction *found = m_actions.value(id);
    Q_ASSERT_X(found, "MainWindow::action", qPrintable(id));
    return found;
}

QAction *MainWindow::command(QMenu *menu, const QString &id, const QString &text,
                             const QList<QKeySequence> &shortcuts, std::function<void()> handler)
{
    auto *action = new QAction(text, this);
    action->setObjectName(id);
    action->setShortcuts(shortcuts);
    action->setProperty("defaults", QVariant::fromValue(shortcuts));
    addAction(action); // keeps shortcuts working while the menu bar is hidden
    menu->addAction(action);
    if (handler)
        connect(action, &QAction::triggered, this, handler);
    m_commands << action;
    return action;
}

void MainWindow::createActions()
{
    auto *file = menuBar()->addMenu(tr("&File"));
    auto *edit = menuBar()->addMenu(tr("&Edit"));
    auto *view = menuBar()->addMenu(tr("&View"));
    auto *go = menuBar()->addMenu(tr("&Go"));
    auto *favorites = menuBar()->addMenu(tr("F&avorites"));
    favorites->setObjectName(QStringLiteral("favoritesMenu"));
    auto *tools = menuBar()->addMenu(tr("&Tools"));
    auto *help = menuBar()->addMenu(tr("&Help"));
    using K = QKeySequence;

    // File
    auto *openAction = command(file, "open", tr("&Open…"), {K(Qt::CTRL | Qt::Key_O)},
                               [this] { openFileDialog(); });
    command(file, "openFolder", tr("Open &Folder…"), {K(Qt::CTRL | Qt::SHIFT | Qt::Key_O)},
            [this] { openFolderDialog(); });
    auto *recent = file->addMenu(tr("Open &Recent"));
    recent->setObjectName(QStringLiteral("recentMenu"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent] { fillRecentMenu(recent); });
    command(file, "newWindow", tr("&New Window"), {K(Qt::CTRL | Qt::Key_N)}, [] {
        auto *window = new MainWindow;
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
    });
    file->addSeparator();
    command(file, "reload", tr("Re&load"), {K(Qt::CTRL | Qt::Key_R)}, [this] {
        m_pipeline.clearCache();
        rescan();
        showCurrent();
    });
    command(file, "saveCopy", tr("&Save a Copy As…"), {K(Qt::CTRL | Qt::Key_S)},
            [this] { saveCopy(); });
    command(file, "print", tr("&Print…"), {K(Qt::CTRL | Qt::Key_P)}, [this] { print(); });
    file->addSeparator();
    command(file, "rename", tr("Re&name…"), {K(Qt::Key_F2)}, [this] { renameFile(); });
    command(file, "copyTo", tr("Cop&y to Folder…"), {}, [this] { copyOrMove(false); });
    command(file, "moveTo", tr("Mo&ve to Folder…"), {}, [this] { copyOrMove(true); });
    command(file, "trash", tr("Move to &Trash"),
            {K(Qt::Key_Delete), K(Qt::CTRL | Qt::Key_Backspace)}, [this] { removeFile(false); });
    command(file, "delete", tr("&Delete Permanently…"), {K(Qt::SHIFT | Qt::Key_Delete)},
            [this] { removeFile(true); });
    file->addSeparator();
    command(file, "newFolder", tr("New Fol&der…"), {}, [this] {
        if (m_directory.isEmpty())
            return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("New Folder"), tr("Folder name:"),
                                                   QLineEdit::Normal, QString(), &ok);
        if (!ok || name.isEmpty())
            return;
        // One folder, here: not a path, not the folder above.
        if (name == QLatin1String(".") || name == QLatin1String("..") || name.contains(QLatin1Char('/'))
            || name.contains(QLatin1Char('\\'))) {
            QMessageBox::warning(this, tr("New Folder"), tr("\"%1\" is not a valid folder name.").arg(name));
            return;
        }
        if (!QDir(m_directory).mkdir(name))
            QMessageBox::warning(this, tr("New Folder"), tr("The folder could not be created."));
    });
    command(file, "openMap", tr("Show Location on a Ma&p…"), {}, [this] { openMap(); });
    command(file, "reveal", tr("S&how in File Manager"), {}, [this] {
        if (!m_shownPath.isEmpty())
            FileOps::showInFileManager(m_shownPath);
    });
    command(file, "openExternal", tr("Open in Default Application"), {}, [this] {
        if (!m_shownPath.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_shownPath));
    });
    file->addSeparator();
    command(file, "closeImage", tr("Close &Image"), {K(Qt::CTRL | Qt::SHIFT | Qt::Key_W)}, [this] {
        cancelPendingWork();
        m_directory.clear();
        m_playlist.clear();
        watch(QString());
        showEmpty();
    });
    command(file, "closeWindow", tr("&Close Window"), {K(Qt::CTRL | Qt::ALT | Qt::Key_W)},
            [this] { close(); });
    command(file, "quit", tr("&Quit"), {K(Qt::CTRL | Qt::Key_Q)},
            [] { QApplication::closeAllWindows(); })->setMenuRole(QAction::QuitRole);

    // Edit
    command(edit, "copyImage", tr("&Copy Image"), {K(Qt::CTRL | Qt::Key_C)}, [this] {
        // A region chosen with Shift + drag is what is copied, as in other image programs.
        const QRect region = m_view->selection();
        withFullImage([this, region](const QImage &image) {
            QApplication::clipboard()->setImage(image);
            if (!region.isEmpty())
                notify(tr("Copied the selection, %1 × %2").arg(image.width()).arg(image.height()), 2500);
        }, region);
    });
    command(edit, "copyFile", tr("Copy &File"), {}, [this] { copyFileToClipboard(); });
    command(edit, "copyPath", tr("Copy File &Path"), {K(Qt::CTRL | Qt::SHIFT | Qt::Key_C)}, [this] {
        if (!m_shownPath.isEmpty())
            QApplication::clipboard()->setText(QDir::toNativeSeparators(m_shownPath));
    });
    command(edit, "copyName", tr("Copy File Na&me"), {}, [this] {
        if (!m_shownPath.isEmpty())
            QApplication::clipboard()->setText(QFileInfo(m_shownPath).fileName());
    });
    command(edit, "copyColor", tr("Copy Color Under Cursor"), {K(Qt::Key_C)}, [this] { copyPixel(-1); });
    auto *colorMenu = edit->addMenu(tr("Copy Color &As"));
    colorMenu->setObjectName(QStringLiteral("colorMenu"));
    command(colorMenu, "copyColorHex", tr("&Hex  (#rrggbb)"), {}, [this] { copyPixel(0); });
    command(colorMenu, "copyColorRgb", tr("&RGB  (rgb(r, g, b))"), {}, [this] { copyPixel(1); });
    command(colorMenu, "copyColorHsl", tr("H&SL  (hsl(h, s%, l%))"), {}, [this] { copyPixel(2); });
    command(colorMenu, "copyPixelPosition", tr("Pixel &Position  (x, y)"), {}, [this] { copyPixel(3); });
    command(edit, "paste", tr("P&aste Image"), {K(Qt::CTRL | Qt::Key_V)}, [this] {
        const QImage image = QApplication::clipboard()->image();
        if (image.isNull())
            return;
        cancelPendingWork();
        m_directory.clear();
        m_playlist.clear();
        watch(QString());
        showEmpty();
        LoadResult result;
        result.image = image;
        result.fullSize = image.size();
        ImageLoader::attachDisplay(result); // through the color vision transform, as files are
        m_view->setImage(result);
        setWindowTitle(tr("Clipboard - Revelio"));
        updateStatus();
        updateHistogram();
    });
    edit->addSeparator();
    command(edit, "preferences", tr("Pre&ferences…"), {K(Qt::CTRL | Qt::Key_Comma)},
            [this] { preferences(); })->setMenuRole(QAction::PreferencesRole);

    // View
    auto *fit = command(view, "fit", tr("&Fit to Window"), {K(Qt::Key_F)},
                        [this] {
                            m_fitForThisRun = false;
                            m_view->fitToWindow();
                        });
    command(view, "fitWidth", tr("Fit to &Width"), {K(Qt::Key_W)},
            [this] {
                m_fitForThisRun = false;
                m_view->fitToWidth();
            });
    command(view, "fitHeight", tr("Fit to Hei&ght"), {K(Qt::SHIFT | Qt::Key_H)},
            [this] {
                m_fitForThisRun = false;
                m_view->fitToHeight();
            });
    auto *actual = command(view, "actualSize", tr("&Actual Size"), {K(Qt::Key_1)},
                           [this] { m_view->actualSize(); });
    command(view, "zoomIn", tr("Zoom &In"),
            {K(Qt::Key_Plus), K(Qt::Key_Equal), K(Qt::CTRL | Qt::Key_Plus),
             K(Qt::CTRL | Qt::Key_Equal)},
            [this] { m_view->zoomIn(); });
    command(view, "zoomOut", tr("Zoom &Out"), {K(Qt::Key_Minus), K(Qt::CTRL | Qt::Key_Minus)},
            [this] { m_view->zoomOut(); });
    auto *integer = command(view, "integerZoom", tr("Inte&ger Zoom"), {});
    integer->setCheckable(true);
    connect(integer, &QAction::toggled, m_view, &ImageView::setIntegerZoom);
    const std::pair<const char *, QPointF> pans[] = {
        {"panLeft", {80, 0}}, {"panRight", {-80, 0}}, {"panUp", {0, 80}}, {"panDown", {0, -80}}};
    const QString panNames[] = {tr("Pan Left"), tr("Pan Right"), tr("Pan Up"), tr("Pan Down")};
    const Qt::Key panKeys[] = {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down};
    auto *panMenu = view->addMenu(tr("P&an"));
    panMenu->setObjectName(QStringLiteral("panMenu"));
    for (int i = 0; i < 4; ++i) {
        command(panMenu, QLatin1String(pans[i].first), panNames[i], {K(Qt::SHIFT | panKeys[i])},
                [this, delta = pans[i].second] { m_view->panBy(delta); });
    }
    command(view, "zoomTo", tr("&Zoom To…"), {K(Qt::Key_Z)}, [this] {
        bool ok = false;
        const int percent = QInputDialog::getInt(this, tr("Zoom"), tr("Percent:"),
                                                 qRound(m_view->zoom() * 100), 1, 6400, 10, &ok);
        if (ok)
            setZoomPercent(percent);
    });
    auto *lock = command(view, "lockView", tr("&Lock Zoom and Position"), {K(Qt::Key_L)});
    lock->setCheckable(true);
    connect(lock, &QAction::toggled, m_view, &ImageView::setViewLocked);
    view->addSeparator();

    auto *transform = view->addMenu(tr("&Transform"));
    auto *rotate = command(transform, "rotateRight", tr("Rotate &Clockwise"), {K(Qt::Key_R)},
                           [this] { m_view->rotateClockwise(); });
    command(transform, "rotateLeft", tr("Rotate Counterclock&wise"), {K(Qt::SHIFT | Qt::Key_R)},
            [this] { m_view->rotateCounterClockwise(); });
    command(transform, "rotateHalf", tr("Rotate &180°"), {}, [this] { m_view->rotateHalf(); });
    command(transform, "flipH", tr("Flip &Horizontal"), {K(Qt::Key_H)},
            [this] { m_view->flipHorizontal(); });
    command(transform, "flipV", tr("Flip &Vertical"), {K(Qt::Key_V)},
            [this] { m_view->flipVertical(); });
    command(transform, "resetTransform", tr("&Reset Rotation and Flips"), {K(Qt::Key_0)},
            [this] { m_view->resetTransform(); });

    auto *animation = view->addMenu(tr("A&nimation and Pages"));
    animation->setObjectName(QStringLiteral("animationMenu"));
    command(animation, "playPause", tr("&Play/Pause"), {K(Qt::Key_Space)}, [this] {
        if (m_view->isAnimated())
            m_view->togglePause();
        else if (m_slideshow.isActive())
            m_slideshow.stop();
        else if (m_inSlideshow)
            m_slideshow.start();
    });
    command(animation, "nextFrame", tr("Next &Frame"), {K(Qt::Key_Period)},
            [this] { m_view->nextFrame(); });
    command(animation, "extractFrame", tr("E&xtract Current Frame…"), {},
            [this] { saveCopy(); });
    for (const double speed : {0.5, 1.0, 2.0}) {
        command(animation, QStringLiteral("speed%1").arg(int(speed * 100)),
                tr("Speed %1×").arg(speed), {},
                [this, speed] { m_view->setPlaybackSpeed(speed); });
    }
    auto page = [this](int delta) {
        const int next = m_view->page() + delta;
        if (!canActOnShownImage() || next < 0 || next >= m_view->pageCount())
            return;
        m_pipeline.showPage(next);
    };
    command(animation, "nextPage", tr("Next Pa&ge"), {K(Qt::CTRL | Qt::Key_PageDown)},
            [page] { page(1); });
    command(animation, "previousPage", tr("Pre&vious Page"), {K(Qt::CTRL | Qt::Key_PageUp)},
            [page] { page(-1); });
    view->addSeparator();
    createViewExtras(view, animation);
    createColorVisionMenu(view);

    auto panel = [this, view](QDockWidget *dock, const QString &id, const QString &text,
                              const K &key) {
        QAction *action = dock->toggleViewAction();
        action->setObjectName(id);
        action->setText(text);
        action->setShortcut(key);
        action->setProperty("defaults", QVariant::fromValue(QList<K>{key}));
        addAction(action);
        view->addAction(action);
        m_commands << action;
        return action;
    };
    auto *info = panel(m_metadataDock, "information", tr("Image &Information"), K(Qt::Key_I));
    panel(m_histogramDock, "histogram", tr("Histogra&m"), K(Qt::Key_M));
    view->addSeparator();

    command(view, "fullScreen", tr("F&ull Screen"), {K(Qt::Key_F11), K(K::FullScreen)},
            [this] { toggleFullScreen(); });
    command(view, "slideshow", tr("&Slideshow"), {K(Qt::Key_F5)}, [this] {
        if (m_inSlideshow)
            stopSlideshow();
        else
            startSlideshow();
    });
    command(view, "escape", tr("Leave Slideshow or Full Screen"), {K(Qt::Key_Escape)}, [this] { escape(); });
    auto windowFlag = [this, view](const QString &id, const QString &text, Qt::WindowType flag) {
        QAction *action = command(view, id, text, {});
        action->setCheckable(true);
        connect(action, &QAction::toggled, this, [this, flag](bool on) {
            setWindowFlag(flag, on);
            show(); // changing flags hides the window
        });
    };
    windowFlag("borderless", tr("&Borderless Window"), Qt::FramelessWindowHint);
    windowFlag("onTop", tr("Always on &Top"), Qt::WindowStaysOnTopHint);
    // How much of the interface shows, and moving between its parts.
    auto *pin = command(view, "pinControls", tr("Always Show &Controls"), {});
    pin->setCheckable(true);
    pin->setChecked(Settings::pinControls.value());
    connect(pin, &QAction::toggled, this, [this](bool on) {
        Settings::pinControls.set(on);
        if (m_controls)
            m_controls->setPinned(on);
    });
    auto *infoLine = command(view, "infoLine", tr("Show Info &Line"), {});
    infoLine->setCheckable(true);
    infoLine->setChecked(Settings::infoLine.value());
    connect(infoLine, &QAction::toggled, this, [this](bool on) {
        Settings::infoLine.set(on);
        statusBar()->setVisible(on && !isFullScreen());
        updateChrome();
    });
    command(view, "nextPane", tr("Next &Pane"), {K(Qt::Key_F6)}, [this] { focusPane(1); });
    command(view, "previousPane", tr("Previous Pa&ne"), {K(Qt::SHIFT | Qt::Key_F6)}, [this] { focusPane(-1); });
    view->addSeparator();

    // Sorting and what a folder scan includes
    auto *sortMenu = view->addMenu(tr("So&rt By"));
    sortMenu->setObjectName(QStringLiteral("sortMenu"));
    auto *keys = new QActionGroup(this);
    const QStringList names{tr("Name"), tr("Date Modified"), tr("File Size"),
                            tr("Date Created"), tr("Dimensions"), tr("File Type"),
                            tr("Date Taken (EXIF)")};
    for (int i = 0; i < names.size(); ++i) {
        QAction *action = sortMenu->addAction(names.at(i));
        action->setCheckable(true);
        action->setChecked(i == int(m_options.key));
        keys->addAction(action);
        connect(action, &QAction::triggered, this, [this, i] { setSort(SortKey(i)); });
        m_sortActions << action;
    }
    sortMenu->addSeparator();
    auto toggle = [this](QMenu *menu, const QString &text, bool checked,
                         std::function<void(bool)> changed) {
        QAction *action = menu->addAction(text);
        action->setCheckable(true);
        action->setChecked(checked);
        connect(action, &QAction::toggled, this, changed);
        return action;
    };
    m_descendingAction = toggle(sortMenu, tr("Descending"), m_options.descending,
                                [this](bool on) { setDescending(on); });
    m_recursiveAction = toggle(view, tr("Include &Subfolders"), m_options.recursive,
                               [this](bool on) { setRecursive(on); });
    m_recursiveAction->setObjectName(QStringLiteral("recursive"));
    toggle(view, tr("Show &Hidden Files"), m_options.hidden, [this](bool on) {
        m_options.hidden = on;
        Settings::hidden.set(on);
        rescan();
    })->setObjectName(QStringLiteral("hiddenFiles"));

    // Go
    auto navigate = [this](void (Playlist::*move)()) {
        return [this, move] { step(move); };
    };
    auto *previous = command(go, "previous", tr("&Previous"),
                             {K(Qt::Key_Left), K(Qt::Key_PageUp)}, navigate(&Playlist::previous));
    auto *next = command(go, "next", tr("&Next"), {K(Qt::Key_Right), K(Qt::Key_PageDown)},
                         navigate(&Playlist::next));
    command(go, "first", tr("&First"), {K(Qt::Key_Home)}, navigate(&Playlist::first));
    command(go, "last", tr("&Last"), {K(Qt::Key_End)}, navigate(&Playlist::last));
    command(go, "random", tr("&Random Image"), {K(Qt::Key_X)}, navigate(&Playlist::random));
    command(go, "jump", tr("&Jump to Number…"), {K(Qt::Key_J)}, [this] {
        if (m_playlist.isEmpty())
            return;
        bool ok = false;
        const int number = QInputDialog::getInt(this, tr("Jump"), tr("Image number:"),
                                                m_playlist.index() + 1, 1, m_playlist.count(), 1,
                                                &ok);
        if (ok && m_playlist.select(number - 1))
            showCurrent();
    });
    command(go, "filter", tr("Filter by &Name…"), {K(Qt::CTRL | Qt::Key_F)}, [this] {
        bool ok = false;
        const QString text = QInputDialog::getText(this, tr("Filter"),
                                                   tr("Show files whose name contains:"),
                                                   QLineEdit::Normal, m_playlist.filter(), &ok);
        if (!ok)
            return;
        m_playlist.setFilter(text);
        Settings::filter.set(text);
        showCurrent();
    });
    command(go, "parent", tr("Pare&nt Folder"), {K(Qt::ALT | Qt::Key_Up)}, [this] {
        QDir dir(m_directory);
        if (!m_directory.isEmpty() && dir.cdUp())
            open({dir.absolutePath()});
    });
    go->addSeparator();
    toggle(go, tr("&Wrap Around at Ends"), Settings::wrap.value(),
           [this](bool on) {
               m_playlist.setWraps(on);
               Settings::wrap.set(on);
           })->setObjectName(QStringLiteral("wrap"));
    m_shuffle = toggle(go, tr("Shu&ffle Slideshow"), false, [](bool) {});
    m_shuffle->setObjectName(QStringLiteral("shuffle"));

    // Tools
    command(tools, "compare", tr("&Compare With…"), {}, [this] { compare(); });
    command(tools, "duplicates", tr("Find &Duplicate Files"), {}, [this] { findDuplicates(false); });
    command(tools, "similar", tr("Find &Similar Images"), {}, [this] { findDuplicates(true); });
    command(tools, "exportList", tr("&Export File List…"), {}, [this] {
        const QString target = QFileDialog::getSaveFileName(this, tr("Export File List"),
                                                            QStringLiteral("images.txt"));
        if (target.isEmpty())
            return;
        QFile out(target);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text))
            out.write(m_playlist.files().join('\n').toUtf8() + '\n');
        else
            QMessageBox::warning(this, tr("Revelio"), out.errorString());
    });

    createTabActions(file, go);
    createBrowseExtras(file, edit, view, go, favorites, tools);
    createBatchExtras(file, edit, tools);
    createEditExtras(file, edit, view, tools);

    command(help, "shortcuts", tr("&Keyboard Shortcuts"), {K(Qt::Key_Question), K(Qt::Key_F1)},
            [this] { openShortcutSheet(); });
    command(help, "commands", tr("&Find Command…"), {K(Qt::CTRL | Qt::Key_K), K(Qt::CTRL | Qt::SHIFT | Qt::Key_P)},
            [this] { findCommand(); });
    if (!CommandLineTool::target().isEmpty()) { // where no installer provides the command
        command(help, "commandLineTool", tr("Install Command Line Tool…"), {},
                [this] { installCommandLineTool(); })
            ->setMenuRole(QAction::ApplicationSpecificRole);
    }
    command(help, "checkForUpdates", tr("Check for &Updates…"), {}, [this] { checkForUpdates(); });
    command(help, "about", tr("&About Revelio"), {}, [this] { about(); })
        ->setMenuRole(QAction::AboutRole);

    const QList<QAction *> named = findChildren<QAction *>();
    for (QAction *action : named) {
        // Qt names some actions of its own, such as the clear button of a line edit.
        if (action->objectName().isEmpty() || action->objectName().startsWith(QLatin1String("_q_")))
            continue;
        Q_ASSERT_X(!m_actions.contains(action->objectName()), "createActions",
                   qPrintable(action->objectName())); // one action per id
        m_actions.insert(action->objectName(), action);
    }

    // The floating controls (createChrome) replace the toolbar of earlier versions.
    Q_UNUSED(openAction)
    Q_UNUSED(previous)
    Q_UNUSED(next)
    Q_UNUSED(fit)
    Q_UNUSED(actual)
    Q_UNUSED(rotate)
    Q_UNUSED(info)
}

void MainWindow::applySettings()
{
    const QSettings settings;
    m_view->setBackground(ImageView::Background(Settings::background.value()),
                          QColor(Settings::backgroundColor.value()));
    m_view->setScrollPans(Settings::scrollPans.value());
    const bool managed = Settings::colorManaged.value();
    if (managed != ImageLoader::colorManagement()) {
        ImageLoader::setColorManagement(managed);
        m_pipeline.clearCache();
    }
    action("colorManagement")->setChecked(managed);
    applyMemoryMode();
    m_thumbTimer.start(); // pictures made under another correction are made again
    if (Settings::thumbnails.value() != m_thumbnailsOn) {
        // Pictures in the File List turned on or off: drop what was made and rebuild the rows.
        m_thumbnailsOn = Settings::thumbnails.value();
        m_thumbs.clear();
        m_listed.clear();
        refreshFileList();
    }
    m_status->setText(statusText()); // what the info line says may have changed
    updateChrome();
    applyColorVision();
    Overlay::setAnimated(!m_powerSaving);
    if (!m_inSlideshow)
        m_view->setTransitions(browsingFade(), 120);
    m_view->setScrollBars(Settings::scrollBars.value());
    m_view->setBorder(Settings::border.value());
    const QColor accent(Settings::accent.value());
    QPalette palette = QGuiApplication::palette();
    if (accent.isValid()) {
        palette.setColor(QPalette::Highlight, accent);
        palette.setColor(QPalette::HighlightedText,
                         accent.lightnessF() > 0.55 ? Qt::black : Qt::white);
        qApp->setPalette(palette);
    } else if (qApp->property("accentApplied").toBool()) {
        qApp->setPalette(QApplication::style()->standardPalette()); // back to the system colors
    }
    qApp->setProperty("accentApplied", accent.isValid());
    QSet<QByteArray> off;
    const QStringList disabled = Settings::disabledFormats.value();
    for (const QString &name : disabled)
        off.insert(name.toLatin1());
    Playlist::setDisabledFormats(off);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    const int theme = Settings::theme.value();
    QGuiApplication::styleHints()->setColorScheme(theme == 1   ? Qt::ColorScheme::Light
                                                  : theme == 2 ? Qt::ColorScheme::Dark
                                                               : Qt::ColorScheme::Unknown);
#endif
    Theme::install(qApp); // after the colors and the accent are settled
    for (QAction *action : std::as_const(m_commands)) {
        const QString key = "shortcuts/" + action->objectName();
        if (settings.contains(key))
            action->setShortcut(QKeySequence(settings.value(key).toString(),
                                             QKeySequence::PortableText));
        else
            action->setShortcuts(action->property("defaults").value<QList<QKeySequence>>());
    }
}

// ---------------------------------------------------------------- browsing

void MainWindow::open(const QStringList &paths)
{
    if (paths.isEmpty())
        return;

    const QFileInfo first(paths.first());
    if (paths.size() == 1 && first.isDir()) {
        cancelPendingWork();
        m_playlist.clear();
        m_directory = first.absoluteFilePath();
        addRecent(m_directory);
        watch(m_directory);
        scan(m_directory, QString());
        return;
    }

    QStringList files;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.isDir())
            files << info.absoluteFilePath();
    }
    if (files.isEmpty())
        return;

    // Files that arrive while the list is being gathered join it; the picture on show stays.
    const QString keep = m_gathering ? m_playlist.current() : QString();
    cancelPendingWork();
    m_directory = files.size() == 1 && QFileInfo::exists(files.first())
                      ? QFileInfo(files.first()).absolutePath()
                      : QString();
    m_playlist.clear();
    m_playlist.set(files, !keep.isEmpty() && files.contains(keep) ? keep : files.first());
    addRecent(files.first());
    watch(m_directory);
    showCurrent(); // show the requested file before the folder scan finishes
    if (!m_directory.isEmpty())
        scan(m_directory, files.first());
}

void MainWindow::scan(const QString &directory, const QString &current)
{
    constexpr int kMaximumWatched = 200; // each watched folder costs a system resource
    const quint64 generation = ++m_scanGeneration;
    ++m_sortGeneration; // a fresh scan is already sorted
    m_scanPending = true;
    const ScanOptions options = m_options;
    const ImageFilter filter = m_imageFilter;
    m_scanPool.start([this, directory, current, options, filter, generation] {
        QStringList files = Playlist::scanDirectory(directory, options);
        files = filterFiles(files, filter, &m_cancelTools);
        QStringList folders;
        if (options.recursive) {
            QDirIterator iterator(directory, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                                  QDirIterator::Subdirectories);
            while (iterator.hasNext() && folders.size() < kMaximumWatched)
                folders << iterator.next();
        }
        QMetaObject::invokeMethod(this, [this, files, folders, current, generation]() mutable {
            if (generation != m_scanGeneration)
                return;
            m_scanPending = false;
            m_watcher->addFolders(folders);
            // Keep the open file even if its extension did not match.
            if (!current.isEmpty() && !files.contains(current) && QFileInfo::exists(current))
                files.prepend(current);

            const QString before = m_playlist.current();
            const int index = m_playlist.index();
            m_playlist.set(files, before.isEmpty() ? current : before);
            // The shown file went away: stay at the same position.
            if (!before.isEmpty() && m_playlist.current() != before && !m_playlist.isEmpty())
                m_playlist.select(qBound(0, index, m_playlist.count() - 1));

            if (!m_selectAfterScan.isEmpty()) {
                if (m_playlist.select(m_selectAfterScan))
                    showCurrent();
                m_selectAfterScan.clear();
            }
            if (m_playlist.isEmpty())
                showEmpty(m_playlist.allFiles().isEmpty()
                              ? (m_imageFilter.isEmpty() ? tr("No supported images in this folder.")
                                                         : tr("No file matches the search."))
                              : tr("No file matches the filter."));
            else if (m_playlist.current() != m_shownPath)
                showCurrent();
            else {
                updateStatus();
                m_pipeline.preloadNeighbors(); // the image came first, before its neighbors were known
            }
            startSlideshowWhenReady();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::rescan()
{
    if (!m_directory.isEmpty())
        scan(m_directory, QString());
}

void MainWindow::resort(bool remember)
{
    if (remember) {
        Settings::sortKey.set(int(m_options.key));
        Settings::sortDescending.set(m_options.descending);
    }
    // A scan under way would deliver the old order: start it again instead.
    if (m_scanPending) {
        scan(m_directory, m_playlist.current());
        return;
    }

    // Sorting reads file attributes, so it runs on the worker as well.
    const quint64 generation = ++m_sortGeneration;
    const ScanOptions options = m_options;
    const QStringList files = m_playlist.allFiles();
    m_scanPool.start([this, files, options, generation] {
        QStringList sorted = files;
        Playlist::sort(sorted, options.key, options.descending);
        QMetaObject::invokeMethod(this, [this, sorted, generation] {
            if (generation != m_sortGeneration)
                return;
            // Files may have been removed or renamed in the meantime.
            const QStringList present = m_playlist.allFiles();
            const QSet<QString> still(present.begin(), present.end());
            QStringList kept;
            for (const QString &path : sorted) {
                if (still.contains(path))
                    kept << path;
            }
            if (kept.size() == present.size()) {
                m_playlist.set(kept, m_playlist.current());
                updateStatus();
                m_pipeline.preloadNeighbors(); // new order, new neighbors
            } else {
                resort(false);
            }
        }, Qt::QueuedConnection);
    });
}

void MainWindow::setSort(SortKey key, bool remember)
{
    m_options.key = key;
    m_sortActions.at(int(key))->setChecked(true);
    resort(remember);
}

void MainWindow::setDescending(bool descending, bool remember)
{
    m_options.descending = descending;
    {
        const QSignalBlocker blocker(m_descendingAction);
        m_descendingAction->setChecked(descending);
    }
    resort(remember);
}

void MainWindow::setRecursive(bool recursive, bool remember)
{
    if (m_options.recursive == recursive)
        return;
    m_options.recursive = recursive;
    {
        const QSignalBlocker blocker(m_recursiveAction);
        m_recursiveAction->setChecked(recursive);
    }
    if (remember)
        Settings::recursive.set(recursive);
    if (!recursive)
        watch(m_directory);
    rescan();
}

void MainWindow::watch(const QString &directory)
{
    m_watchedFolderModified = QFileInfo(directory).lastModified(); // compared once it is watched
    m_watcher->setFolders(directory.isEmpty() ? QStringList() : QStringList{directory});
}

void MainWindow::watchShownFile()
{
    const QFileInfo info(m_shownPath);
    m_shownModified = info.lastModified();
    m_shownSize = info.exists() ? info.size() : -1;
    m_watcher->setFile(info.isFile() ? m_shownPath : QString());
}

// The file on screen was written to, possibly by replacing it.
void MainWindow::reloadShownFile()
{
    const QFileInfo info(m_shownPath);
    if (m_shownPath.isEmpty() || !info.exists())
        return; // deletion is handled by the folder watch
    const bool changed = info.lastModified() != m_shownModified || info.size() != m_shownSize;
    if (changed && !Ratings::isOwnWrite(m_shownPath, info.lastModified(), info.size())) {
        showCurrent();
    } else {
        // A rating written into the file changes its metadata, not its picture.
        m_shownModified = info.lastModified();
        m_shownSize = info.size();
        m_watcher->setFile(m_shownPath); // watched again if it was replaced
    }
}

void MainWindow::cancelPendingWork()
{
    ++m_scanGeneration;
    ++m_sortGeneration;
    m_scanPending = false;
    m_pipeline.cancel();
}

void MainWindow::showCurrent()
{
    const QString path = m_playlist.current();
    if (path.isEmpty()) {
        showEmpty(m_playlist.filter().isEmpty() ? QString() : tr("No file matches the filter."));
        return;
    }
    if (path != m_shownPath && !m_shownPath.isEmpty())
        m_previousPath = m_shownPath;
    m_shownPath = path;
    readShownRating();
    m_sizePath.clear(); // the size is read again for each showing
    m_informationSource.reset();
    watchShownFile();
    // Free the previous image first, unless its view settings are to be kept, or it is to
    // fade into the next one (then a slow load shows it with the busy line).
    if (!m_inSlideshow && !action("lockView")->isChecked()
        && !(m_view->transitions() && m_view->hasImage()))
        m_view->clear(QString()); // a slow load shows the busy line, a quick one nothing
    m_metadata->clear();
    setWindowTitle(QStringLiteral("%1 - Revelio").arg(QFileInfo(path).fileName()));
    updateStatus();
    updateTabTitle();
    m_pipeline.show(path);
    if (m_busy)
        m_busy->start();
}

void MainWindow::showEmpty(const QString &message)
{
    if (m_busy)
        m_busy->stop();
    stopSlideshow();
    m_pipeline.cancel();
    m_shownPath.clear();
    m_shownRating = 0;
    m_informationSource.reset();
    watchShownFile();
    m_view->clear(message);
    m_metadata->clear();
    setWindowTitle(QStringLiteral("Revelio"));
    updateStatus();
    updateHistogram();
    releaseMemory();
    updateTabTitle();
}

void MainWindow::imageLoaded(const LoadResult &result)
{
    if (result.path != m_shownPath)
        return;
    if (m_busy)
        m_busy->stop();
    if (!result.error.isEmpty())
        m_lastDecodeError = QDir::toNativeSeparators(result.path) + QStringLiteral(": ") + result.error;
    if (!result.error.isEmpty() && m_stepDirection != 0 && m_playlist.count() > 1
        && m_skipped < m_playlist.count() - 1) {
        ++m_skipped;
        if (m_stepDirection > 0)
            m_playlist.next();
        else
            m_playlist.previous();
        showCurrent();
        notify(tr("Skipped %n unreadable file(s).", nullptr, m_skipped), 4000);
        return;
    }
    m_stepDirection = 0;
    m_view->setImage(result);
    if (m_inSlideshow && Settings::slideshowName.value())
        m_view->setOverlay(QFileInfo(result.path).fileName());
    m_informationSource = result;
    loadInformation();
    if (result.path != m_pixelPath)
        showPixel(QPoint(), QColor(), QString()); // another image: the old pixel means nothing
    updateStatus();
    updateHistogram();
    m_pipeline.preloadNeighbors();
}

// Reads the shown picture's properties once the Information panel is open to show them.
void MainWindow::loadInformation()
{
    if (!m_informationSource || !m_metadataDock->isVisible())
        return;
    m_pipeline.loadMetadata(*m_informationSource);
    m_informationSource.reset();
}

void MainWindow::updateStatus()
{
    m_status->setText(statusText());
    refreshFileList();
    updateChrome();
}

void MainWindow::updateViewStatus()
{
    m_status->setText(statusText());
    if (m_controls)
        m_controls->setZoom(m_view->zoom());
}

QString MainWindow::statusText() const
{
    QStringList parts;
    if (!m_playlist.isEmpty() && Settings::infoPosition.value())
        parts << tr("%1 of %2").arg(m_playlist.index() + 1).arg(m_playlist.count());
    const bool details = Settings::infoDetails.value();
    if (const ColorVision::Hue hue = ColorVision::display().highlight; details && hue != ColorVision::Hue::None)
        parts << tr("only %1").arg(ColorVision::hueName(hue));
    if (details && !ColorVision::display().seenAs.isIdentity())
        parts << tr("simulating color blindness");
    if (m_view->hasImage()) {
        if (details && m_view->pageCount() > 1)
            parts << tr("page %1/%2").arg(m_view->page() + 1).arg(m_view->pageCount());
        if (details && m_view->isAnimated()) {
            QString frames = m_view->frameCount() > 0
                                 ? tr("frame %1/%2").arg(m_view->frameIndex() + 1).arg(m_view->frameCount())
                                 : tr("frame %1").arg(m_view->frameIndex() + 1);
            if (m_view->animationDuration() > 0)
                frames += tr(" (%1 s)").arg(m_view->animationDuration() / 1000.0, 0, 'f', 1);
            parts << frames;
        }
        if (Settings::infoZoom.value())
            parts << QStringLiteral("%1%").arg(qRound(m_view->zoom() * 100));
        if (details && m_view->tilt() != 0.0)
            parts << tr("tilt %1°").arg(m_view->tilt(), 0, 'f', 1);
        const QRect selection = m_view->selection();
        if (details && !selection.isEmpty())
            parts << tr("selection %1×%2").arg(selection.width()).arg(selection.height());
    }
    if (details && !m_imageFilter.isEmpty())
        parts << tr("filter: %1").arg(m_imageFilter.describe());
    if (details && !m_playlist.filter().isEmpty())
        parts << tr("name: %1").arg(m_playlist.filter());
    return parts.join(QStringLiteral("   "));
}

void MainWindow::updateHistogram()
{
    if (!m_histogram)
        return;
    if (!m_histogramDock->isVisible()) {
        m_histogram->setImage(QImage());
        return;
    }
    const QImage source = m_view->image();
    // A region chosen with Shift + drag limits the histogram to that part.
    const QRect region = m_view->selection();
    QRect part; // the region in the pixels of the picture held, which may be a reduced one
    if (!region.isEmpty() && !source.isNull() && m_view->imageSize().width() > 0) {
        const double scale = double(source.width()) / m_view->imageSize().width();
        part = QRect(QPoint(int(region.x() * scale), int(region.y() * scale)),
                     QSize(qMax(1, int(region.width() * scale)), qMax(1, int(region.height() * scale))));
    }
    m_histogram->setNote(region.isEmpty() ? QString() : tr("Selection %1 × %2").arg(region.width()).arg(region.height()));
    m_histogram->setImage(source, part);
}

void MainWindow::releaseMemory()
{
    m_pipeline.clearCache();
    QPixmapCache::clear();
    // Freed memory often stays with the process unless the allocator is asked.
    trimHeap();
}

// ---------------------------------------------------------------- files

void MainWindow::openFileDialog()
{
    QStringList patterns;
    const auto formats = QImageReader::supportedImageFormats();
    for (const QByteArray &format : formats)
        patterns << QStringLiteral("*.") + QString::fromLatin1(format);
    for (const QString &suffix : ExtraFormats::suffixes()) {
        const QString pattern = QStringLiteral("*.") + suffix;
        if (!patterns.contains(pattern))
            patterns << pattern;
    }

    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Open Image"), Settings::lastFolder.value(QDir::homePath()),
        tr("Images (%1);;All files (*)").arg(patterns.join(' ')));
    if (files.isEmpty())
        return;
    Settings::lastFolder.set(QFileInfo(files.first()).absolutePath());
    open(files);
}

void MainWindow::openFolderDialog()
{
    const QString folder = QFileDialog::getExistingDirectory(
        this, tr("Open Folder"), Settings::lastFolder.value(QDir::homePath()));
    if (folder.isEmpty())
        return;
    Settings::lastFolder.set(folder);
    open({folder});
}

void MainWindow::addRecent(const QString &path)
{
    QStringList recent = Settings::recent.value();
    recent.removeAll(path);
    recent.prepend(path);
    Settings::recent.set(recent.mid(0, kMaximumRecent));
}

void MainWindow::fillRecentMenu(QMenu *menu)
{
    menu->clear();
    const QStringList recent = Settings::recent.value();
    for (const QString &path : recent) {
        QAction *action = menu->addAction(QDir::toNativeSeparators(path));
        action->setEnabled(QFileInfo::exists(path));
        connect(action, &QAction::triggered, this, [this, path] { open({path}); });
    }
    menu->addSeparator();
    connect(menu->addAction(tr("Clear List")), &QAction::triggered, this,
            [] { Settings::recent.reset(); });
}

// Decodes at full resolution off the GUI thread, then applies the view's
// rotation and flips.
void MainWindow::withFullImage(std::function<void(const QImage &)> use, const QRect &region)
{
    // A pasted image has no file and is already complete.
    if (!canActOnShownImage())
        return;
    if (m_shownPath.isEmpty() || m_view->image().size() == m_view->imageSize()) {
        use(m_view->renderedImage(region));
        return;
    }
    const QString path = m_shownPath;
    const int page = m_view->page();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    m_decodePool.start([this, path, page, use, region] {
        LoadResult result = ImageLoader::decode(path, QSize(), page, false);
        ImageLoader::attachDisplay(result); // shown as the rest is; used as the file is
        QMetaObject::invokeMethod(this, [this, result, use, region] {
            QApplication::restoreOverrideCursor();
            if (result.path != m_shownPath || !canActOnShownImage())
                return;
            if (!result.error.isEmpty()) {
                QMessageBox::warning(this, tr("Revelio"),
                    tr("The full image could not be read, so nothing was done:\n%1")
                        .arg(result.error));
                return;
            }
            m_view->replacePixels(result.image, result.display);
            use(m_view->renderedImage(region));
        }, Qt::QueuedConnection);
    });
}

std::function<void()> MainWindow::holdStill()
{
    const bool slideshow = m_slideshow.isActive();
    const bool rescanDue = m_rescanTimer.isActive();
    m_slideshow.stop();
    m_rescanTimer.stop();
    return [this, slideshow, rescanDue] {
        if (slideshow && m_inSlideshow)
            m_slideshow.start();
        if (rescanDue)
            m_rescanTimer.start();
    };
}

// False while the pixels on screen still belong to the previous file.
bool MainWindow::canActOnShownImage() const
{
    return m_view->hasImage() && m_view->path() == m_shownPath;
}

// False while the old image is still on screen during a fade, after the title and the
// current file have moved on: a file operation would then hit a file not yet seen. A file
// that failed to decode has no image and is still allowed.
bool MainWindow::shownFileIsOnScreen() const
{
    return !m_view->hasImage() || m_view->path() == m_shownPath;
}

bool MainWindow::canActOnShownFile()
{
    if (shownFileIsOnScreen())
        return true;
    notify(tr("Wait for the picture to be shown"), 1500); // not silently dropped
    return false;
}

// The file left this folder: drop it from the list, wherever it now is in it.
void MainWindow::forgetFile(const QString &path)
{
    m_playlist.remove(path);
    if (m_shownPath == path)
        showCurrent();
    else
        updateStatus();
}

void MainWindow::runFileOperation(std::function<QString()> work,
                                  std::function<void(const QString &)> done)
{
    m_fileBusy = true;
    QApplication::setOverrideCursor(Qt::BusyCursor);
    m_filePool.start([this, work, done] {
        Ratings::waitForWrites(); // a rating still being written goes to the file before it moves
        const QString error = work();
        QMetaObject::invokeMethod(this, [this, error, done] {
            QApplication::restoreOverrideCursor();
            m_fileBusy = false;
            done(error);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::renameFile()
{
    if (!canActOnShownFile())
        return;
    const QString path = m_shownPath;
    if (path.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename"), tr("New name:"),
                                               QLineEdit::Normal, QFileInfo(path).fileName(), &ok);
    if (!ok) {
        resume();
        return;
    }
    m_view->releaseFile();
    auto target = std::make_shared<QString>(path);
    runFileOperation(
        [path, name, target] { return FileOps::rename(path, name, target.get()); },
        [this, path, target, resume](const QString &error) {
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Rename"), error);
            } else {
                m_playlist.rename(path, *target);
                if (*target != path) {
                    const QString from = *target;
                    pushUndo(tr("Rename"), [from, path] {
                        return FileOps::rename(from, QFileInfo(path).fileName());
                    });
                }
            }
            // Reload so that the information panel and any animation use the new name.
            if (m_shownPath == path) {
                m_shownPath = *target;
                showCurrent();
            }
            resume();
        });
}

void MainWindow::copyOrMove(bool move)
{
    if (!canActOnShownFile())
        return;
    const QString path = m_shownPath;
    if (path.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    const QString folder = QFileDialog::getExistingDirectory(
        this, move ? tr("Move to Folder") : tr("Copy to Folder"),
        Settings::lastTarget.value(QFileInfo(path).absolutePath()));
    if (folder.isEmpty()) {
        resume();
        return;
    }
    Settings::lastTarget.set(folder);
    if (move)
        m_view->releaseFile();
    auto created = std::make_shared<QString>();
    runFileOperation(
        [path, folder, move, created] {
            return move ? FileOps::moveTo(path, folder, created.get())
                        : FileOps::copyTo(path, folder, created.get());
        },
        [this, path, move, resume, created](const QString &error) {
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Revelio"), error);
                if (move && m_shownPath == path)
                    showCurrent(); // restarts an animation that was released
            } else {
                const QString copy = *created;
                if (!copy.isEmpty()) {
                    if (move)
                        pushUndo(tr("Move"), [copy, path] {
                            return FileOps::moveTo(copy, QFileInfo(path).absolutePath());
                        });
                    else
                        pushUndo(tr("Copy"), [copy] {
                            return FileOps::moveToTrash(copy).isEmpty()
                                       ? QString()
                                       : QObject::tr("The copy could not be moved to the trash.");
                        });
                }
                if (move)
                    forgetFile(path);
                else
                    notify(tr("Copied."), 3000);
            }
            resume();
        });
}

void MainWindow::removeFile(bool permanently)
{
    if (!canActOnShownFile())
        return;
    const QString path = m_shownPath;
    if (path.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    const bool confirm = permanently || Settings::confirmTrash.value();
    if (confirm
        && QMessageBox::question(this, tr("Revelio"),
               (permanently ? tr("Permanently delete this file? This cannot be undone.\n%1")
                            : tr("Move this file to the trash?\n%1"))
                   .arg(QDir::toNativeSeparators(path)),
               QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
               != QMessageBox::Yes) {
        resume();
        return;
    }
    m_view->releaseFile(); // Windows cannot delete a file that is open
    auto inTrash = std::make_shared<FileOps::Trashed>();
    runFileOperation(
        [path, permanently, inTrash] {
            if (permanently)
                return FileOps::permanentlyDelete(path);
            return FileOps::moveToTrash(path, inTrash.get());
        },
        [this, path, resume, inTrash](const QString &error) {
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Revelio"), error);
                if (m_shownPath == path)
                    showCurrent(); // restarts an animation that was released
            } else {
                // The system says where the file went, so that it can be put back.
                const FileOps::Trashed kept = *inTrash;
                if (!kept.isEmpty() && !kept.first().second.isEmpty())
                    pushUndo(tr("Move to Trash"), [kept] { return FileOps::restore(kept); });
                forgetFile(path);
            }
            resume();
        });
}

// Nothing leaves the computer unless the user confirms.
void MainWindow::openMap()
{
    const QString path = m_shownPath;
    m_decodePool.start([this, path] {
        const auto position = gpsPosition(path);
        QMetaObject::invokeMethod(this, [this, path, position] {
            if (path == m_shownPath)
                showMap(position);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::showMap(const std::optional<std::pair<double, double>> &position)
{
    if (!position) {
        notify(tr("This image has no location data."), 4000);
        return;
    }
    const QString url = QStringLiteral("https://www.openstreetmap.org/?mlat=%1&mlon=%2#map=15/%1/%2")
                            .arg(position->first, 0, 'f', 6)
                            .arg(position->second, 0, 'f', 6);
    if (QMessageBox::question(this, tr("Show Location"),
                              tr("This sends the photo's position to openstreetmap.org. Open?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        == QMessageBox::Yes)
        QDesktopServices::openUrl(QUrl(url));
}

void MainWindow::saveCopy(const QRect &region)
{
    if (!canActOnShownImage() || m_fileBusy)
        return;
    const auto resume = holdStill();
    const QString source = m_shownPath;
    QString suggestion = QDir::home().filePath(QStringLiteral("image.png"));
    if (!source.isEmpty())
        suggestion = FileOps::copySuggestion(source);
    const bool animated = m_view->isAnimated();
    const QString title = region.isEmpty() ? tr("Save a Copy") : tr("Save Selection As");
    const QString target = QFileDialog::getSaveFileName(
        this, title, suggestion, tr("Images (*.png *.jpg *.jpeg *.bmp *.tiff *.webp)"));
    const bool overwrites = !target.isEmpty() && FileOps::isSameFile(source, target);
    if (target.isEmpty()
        || (overwrites
            && QMessageBox::warning(this, tr("Revelio"),
                   tr("This overwrites the original file. Metadata will be lost. Continue?"),
                   QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)) {
        resume();
        return;
    }
    // The copy has no camera information unless the user asks for it.
    const QString format = QFileInfo(target).suffix().toLower();
    const bool canHold = format == QLatin1String("jpg") || format == QLatin1String("jpeg")
                         || format == QLatin1String("png") || format == QLatin1String("webp")
                         || format == QLatin1String("tif") || format == QLatin1String("tiff");
    const bool offerMetadata = !animated && canCopyMetadata() && canHold && QFileInfo::exists(source)
                               && !FileOps::isSameFile(source, target);
    withFullImage([this, target, source, animated, title, offerMetadata, resume](const QImage &image) {
        if (image.isNull()) {
            QMessageBox::warning(this, title, tr("The image is too large to export."));
            resume();
            return;
        }
        // Encoding and reading the metadata take their time: not on this thread. The slideshow
        // stays still until the copy is written.
        auto location = std::make_shared<bool>(false);
        runFileOperation(
            [image, target, source, offerMetadata, location] {
                const QString error = FileOps::save(image, target);
                if (error.isEmpty() && offerMetadata)
                    *location = readExifSummary(source).hasGps;
                return error;
            },
            [this, target, source, animated, title, offerMetadata, location, resume,
             size = image.size()](const QString &error) {
                if (!error.isEmpty()) {
                    QMessageBox::warning(this, title, error);
                    resume();
                    return;
                }
                if (offerMetadata) {
                    QMessageBox ask(QMessageBox::Question, title,
                                    *location ? tr("Copy the camera information (EXIF, IPTC) too?\n\n"
                                                   "This photo records where it was taken. The location "
                                                   "would be copied as well.")
                                              : tr("Copy the camera information (EXIF, IPTC) too?"),
                                    QMessageBox::NoButton, this);
                    QPushButton *copy = ask.addButton(tr("Copy Metadata"), QMessageBox::AcceptRole);
                    ask.addButton(tr("Leave It Out"), QMessageBox::RejectRole);
                    ask.exec();
                    if (ask.clickedButton() == static_cast<QAbstractButton *>(copy)) {
                        runFileOperation([source, target, size] { return copyMetadata(source, target, size); },
                                         [this, title, resume](const QString &problem) {
                                             if (!problem.isEmpty())
                                                 QMessageBox::warning(this, title, problem);
                                             else
                                                 notify(tr("Saved with metadata."), 6000);
                                             resume();
                                         });
                        return;
                    }
                }
                notify(animated ? tr("Saved the current frame only. Metadata is not copied.")
                                : tr("Saved. Camera information (metadata) is not copied."),
                       6000);
                resume();
            });
    }, region);
}

void MainWindow::print()
{
    // How the picture fills the paper.
    const QStringList kinds{tr("Fit to page"), tr("Fill the page (crops the edges)"),
                            tr("Custom size (percent of actual size)")};
    bool ok = false;
    const QString kind = QInputDialog::getItem(this, tr("Print"), tr("Scaling:"), kinds,
                                               qBound(0, Settings::printScale.value(), 2),
                                               false, &ok);
    if (!ok)
        return;
    const int scale = qMax(0, int(kinds.indexOf(kind)));
    int percent = Settings::printPercent.value();
    if (scale == 2) {
        percent = QInputDialog::getInt(this, tr("Print"), tr("Percent of actual size:"), percent, 1,
                                       1000, 5, &ok);
        if (!ok)
            return;
    }
    Settings::printScale.set(scale);
    Settings::printPercent.set(percent);
    withFullImage([this, scale, percent](const QImage &image) {
        QPrinter printer(QPrinter::HighResolution);
        printer.setPageOrientation(image.width() > image.height() ? QPageLayout::Landscape
                                                                  : QPageLayout::Portrait);
        QPrintPreviewDialog preview(&printer, this);
        connect(&preview, &QPrintPreviewDialog::paintRequested, this,
                [&image, scale, percent](QPrinter *target) {
                    FileOps::print(image, target, FileOps::PrintScale(scale), percent);
                });
        preview.exec();
    });
}

// ---------------------------------------------------------------- slideshow and tools

void MainWindow::startSlideshow(std::chrono::milliseconds interval)
{
    if (m_playlist.isEmpty())
        return;
    const int milliseconds = interval.count() > 0 ? int(interval.count())
                                                  : Settings::slideshowInterval.value() * 1000;
    m_inSlideshow = true;
    m_view->setTransitions(Settings::slideshowFade.value() && !m_powerSaving);
    if (Settings::slideshowFullScreen.value() && !isFullScreen()) {
        m_slideshowEnteredFullScreen = true;
        toggleFullScreen();
    }
    if (isFullScreen())
        m_view->setCursor(Qt::BlankCursor);
    m_slideshow.start(milliseconds);
}

bool MainWindow::browsingFade() const
{
    return Settings::fade.value() && !m_powerSaving && !m_lowMemory;
}

void MainWindow::startSlideshowWhenReady()
{
    if (!m_slideshowWhenReady || (m_scanPending && !m_directory.isEmpty()))
        return; // the folder's images are not known yet
    const std::chrono::milliseconds interval = *m_slideshowWhenReady;
    m_slideshowWhenReady.reset();
    startSlideshow(interval);
}

void MainWindow::stopSlideshow()
{
    if (!m_inSlideshow)
        return;
    m_slideshow.stop();
    m_inSlideshow = false;
    m_view->setTransitions(browsingFade(), 120);
    m_view->setOverlay(QString());
    m_view->unsetCursor();
    if (m_slideshowEnteredFullScreen && isFullScreen())
        toggleFullScreen();
    m_slideshowEnteredFullScreen = false;
}

void MainWindow::slideshowStep()
{
    if (m_shuffle->isChecked() || Settings::slideshowRandom.value()) {
        m_playlist.random();
    } else if (!Settings::slideshowLoop.value()
               && m_playlist.index() == m_playlist.count() - 1) {
        stopSlideshow();
        return;
    } else {
        m_playlist.next();
        m_pipeline.setTravel(1);
    }
    showCurrent();
}

void MainWindow::findDuplicates(bool similar)
{
    const QStringList files = m_playlist.files();
    if (files.isEmpty())
        return;
    notify(tr("Comparing %n file(s)…", nullptr, files.size()), 15000); // until the result replaces it
    const int tolerance = qBound(0, Settings::similarity.value(), 20);
    m_toolPool.start([this, files, similar, tolerance] {
        const Duplicates::Groups groups =
            similar ? Duplicates::similar(files, tolerance, &m_cancelTools)
                    : Duplicates::exact(files, &m_cancelTools);
        QMetaObject::invokeMethod(this, [this, groups] {
            clearNotice();
            auto *dialog = new DuplicatesDialog(groups, this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            connect(dialog, &DuplicatesDialog::openRequested, this, [this](const QString &path) {
                if (m_playlist.select(path))
                    showCurrent();
            });
            connect(dialog, &DuplicatesDialog::trashRequested, this,
                    [this, dialog = QPointer<DuplicatesDialog>(dialog)](const QStringList &paths) {
                        if (m_fileBusy)
                            return; // the dialog stays, with its ticks
                        batchDelete(paths);
                        if (!dialog)
                            return;
                        // batchDelete is busy once it goes ahead; a "No" leaves the dialog as it was.
                        if (m_fileBusy)
                            dialog->accept();
                    });
            dialog->show();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::compare()
{
    if (m_shownPath.isEmpty())
        return;
    const QString other = QFileDialog::getOpenFileName(this, tr("Compare With"),
                                                       QFileInfo(m_shownPath).absolutePath());
    if (other.isEmpty())
        return;
    auto *dialog = new CompareDialog(m_shownPath, other, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
}

// ---------------------------------------------------------------- window

void MainWindow::toggleFullScreen()
{
    if (isFullScreen())
        setWindowState(windowState() & ~Qt::WindowFullScreen);
    else
        setWindowState(windowState() | Qt::WindowFullScreen);
}

void MainWindow::enterFullScreen()
{
    if (!isFullScreen())
        toggleFullScreen();
}

void MainWindow::fitForThisRun()
{
    setViewForThisRun(ImageView::Fit::Window);
}

void MainWindow::setViewForThisRun(ImageView::Fit fit, double zoomPercent)
{
    m_fitForThisRun = true;
    m_view->setDefaultView(fit, zoomPercent);
    if (!m_view->hasImage())
        return; // the next image is shown this way
    if (zoomPercent > 0.0)
        m_view->setZoomPercent(zoomPercent);
    else
        m_view->setFitMode(fit);
}

void MainWindow::setZoomPercent(double percent)
{
    m_view->setZoomPercent(percent);
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        windows().removeAll(this);
        windows().prepend(this);
    }
    // Also covers full screen entered through the window manager.
    if (event->type() == QEvent::WindowStateChange) {
        const bool chrome = !isFullScreen();
        updateTabBar();
        menuBar()->setVisible(chrome);
        statusBar()->setVisible(chrome && Settings::infoLine.value());
        updateChrome();
        const auto toolbars = findChildren<QToolBar *>();
        for (QToolBar *toolbar : toolbars)
            toolbar->setVisible(chrome);
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::preferences()
{
    SettingsDialog dialog(m_commands, this);
    if (dialog.exec() == QDialog::Accepted)
        applySettings();
}

void MainWindow::about()
{
    QMessageBox::about(this, tr("About Revelio"),
        tr("<h3>Revelio %1</h3>"
           "<p>Lightweight, memory-efficient image viewer.</p>"
           "<p>Copyright © 2026 Ashutosh Das<br>"
           "License: GNU GPL version 2 or any later version. No warranty.</p>")
            .arg(QApplication::applicationVersion()));
}

bool MainWindow::handleFileOpen(QFileOpenEvent *event)
{
    const QString path = event->file();
    if (path.isEmpty())
        return false;
    // The first of them is decoded while the rest of a selection arrives.
    if (m_openedFromOutside.isEmpty() && QFileInfo(path).isFile())
        m_pipeline.preload({path});
    m_openedFromOutside << path;
    m_openFromOutsideTimer.start();
    return true;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // The mouse over the image brings up the controls.
    if (watched == m_view && event->type() == QEvent::MouseMove && m_controls)
        m_controls->pulse();
    // The shortcut in the tip is the one in force now, also after it was changed in the preferences.
    if (watched == m_pixelReadout && event->type() == QEvent::ToolTip)
        m_pixelReadout->setToolTip(pixelReadoutTip());
    if (watched == m_pixelReadout && event->type() == QEvent::MouseButtonRelease
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        copyPixel(-1);
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::showPixel(const QPoint &at, const QColor &color)
{
    showPixel(at, color, color.alpha() == 0 ? tr("transparent") : ColorVision::colorName(color));
}

void MainWindow::step(void (Playlist::*move)())
{
    // Unreadable files are skipped in the direction of travel.
    m_stepDirection = move == &Playlist::next ? 1 : move == &Playlist::previous ? -1 : 0;
    if (m_stepDirection != 0)
        m_pipeline.setTravel(m_stepDirection);
    m_skipped = 0;
    (m_playlist.*move)();
    showCurrent();
}

void MainWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::BackButton) {
        step(&Playlist::previous);
    } else if (event->button() == Qt::ForwardButton) {
        step(&Playlist::next);
    } else {
        QMainWindow::mousePressEvent(event);
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        if (m_dropZone) {
            m_dropZone->setGeometry(m_view->rect());
            m_dropZone->raise();
            m_dropZone->show();
        }
    }
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent *)
{
    if (m_dropZone)
        m_dropZone->hide();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    if (m_dropZone)
        m_dropZone->hide();
    QStringList paths;
    const auto urls = event->mimeData()->urls();
    QUrl remote;
    for (const QUrl &url : urls) {
        if (url.isLocalFile())
            paths << url.toLocalFile();
        else if (remote.isEmpty() && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https")))
            remote = url;
    }
    event->acceptProposedAction();
    if (paths.isEmpty() && !remote.isEmpty()) {
        // After the drop is finished, so that the question does not block the drag.
        QTimer::singleShot(0, this, [this, remote] { openUrl(remote); });
        return;
    }
    CommandLine::Request request;
    request.paths = paths;
    openRequest(request);
}

void MainWindow::contextMenuEvent(QContextMenuEvent *event)
{
    // What is done most to the image at hand; everything else through the palette.
    const QStringList withImage{"copyImage", "copyPath", "", "rotateRight", "rotateLeft", "flipH", "",
                                "openExternal", "externalEditor", "reveal", "", "rename", "trash", "",
                                "information", "fullScreen", "", "commands"};
    const QStringList empty{"open", "openFolder", "paste", "", "commands"};
    QMenu menu(this);
    for (const QString &id : m_view->hasImage() ? withImage : empty) {
        if (id.isEmpty())
            menu.addSeparator();
        else if (QAction *action = findAction(id))
            menu.addAction(action);
    }
    menu.exec(event->globalPos());
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    stopSlideshow();
    scheduleSessionSave(true); // what was open stays as it was before the closing began
    if (m_download)
        m_download->abort();
    if (isFullScreen())
        toggleFullScreen();
    Settings::geometry.set(saveGeometry());
    Settings::windowState.set(saveState());
    Settings::lastImage.set(m_shownPath);
    if (!m_fitForThisRun) {
        Settings::fit.set(int(m_view->preferredFit()));
        const bool rememberZoom = Settings::rememberZoom.value();
        Settings::zoom.set(rememberZoom && m_view->hasImage() && m_view->fitMode() == ImageView::Fit::None
                                           ? m_view->zoom() * 100.0
                                           : 0.0);
    }
    QMainWindow::closeEvent(event);
}
