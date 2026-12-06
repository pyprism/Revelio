// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "colorvision.h"
#include "filewatcher.h"
#include "imageloader.h"
#include "imageview.h"
#include "mainwindow.h"
#include "metadata.h"
#include "playlist.h"
#include "tools.h"

#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileOpenEvent>
#include <QFileSystemWatcher>
#include <QListWidget>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QMutex>
#include <QRandomGenerator>
#include <QWaitCondition>
#include <QSet>
#include <QStatusBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include <QVariantAnimation>

namespace {
// Every decode, as ImageLoader reports it from its worker thread.
struct Decode
{
    QString path;
    QSize bound;
    bool finished;
};
QMutex decodesMutex;
QList<Decode> decodes;
// The next decode of this file waits until released, so that a test can act while it runs.
QString heldPath;
bool holding = false;
QWaitCondition released;

void recordDecode(const QString &path, const QSize &bound, bool finished)
{
    QMutexLocker locker(&decodesMutex);
    decodes.append({path, bound, finished});
    if (!finished && path == heldPath) {
        heldPath.clear();
        holding = true;
        while (holding)
            released.wait(&decodesMutex);
    }
}

void holdNextDecode(const QString &path)
{
    const QMutexLocker locker(&decodesMutex);
    heldPath = path;
}

void release()
{
    const QMutexLocker locker(&decodesMutex);
    heldPath.clear();
    holding = false;
    released.wakeAll();
}

// Releases a held decode before the window that waits for it is destroyed.
struct ReleaseOnExit
{
    ~ReleaseOnExit() { release(); }
};

// How many decodes of `path` have started (or finished), optionally only full-size ones.
int decodeCount(const QString &path, bool finished = false, bool fullSizeOnly = false)
{
    const QMutexLocker locker(&decodesMutex);
    int count = 0;
    for (const Decode &decode : std::as_const(decodes)) {
        if (decode.path == path && decode.finished == finished
            && (!fullSizeOnly || decode.bound.isEmpty()))
            ++count;
    }
    return count;
}

// Decodes that have started of files in `folder` other than `except`.
int decodeCountIn(const QString &folder, const QString &except)
{
    const QMutexLocker locker(&decodesMutex);
    int count = 0;
    for (const Decode &decode : std::as_const(decodes)) {
        if (!decode.finished && decode.path.startsWith(folder) && decode.path != except)
            ++count;
    }
    return count;
}

bool decodeRunning(const QString &path)
{
    return decodeCount(path) > decodeCount(path, true);
}
} // namespace

// Timings of the things a user waits for. They print numbers and only fail when
// something is far slower than it should be, so that a slow CI machine does not
// break the build but a real slowdown does.
class BenchTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;
    QTemporaryDir m_dir;

    // Smooth gradients with noise: decodes about as slowly as a photograph.
    static QImage photoLike(int width, int height, quint32 seed)
    {
        QImage image(width, height, QImage::Format_RGB32);
        QRandomGenerator random(seed);
        for (int y = 0; y < height; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < width; ++x) {
                const int noise = int(random.bounded(24)) - 12;
                line[x] = qRgb(qBound(0, x * 255 / width + noise, 255), qBound(0, y * 255 / height + noise, 255),
                               qBound(0, (x + y) * 255 / (width + height) + noise, 255));
            }
        }
        return image;
    }

    static QImage pattern(int width, int height, int seed)
    {
        QImage image(width, height, QImage::Format_RGB32);
        for (int y = 0; y < height; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < width; ++x)
                line[x] = qRgb((x * 3 + seed) & 255, (y * 5 + seed) & 255, ((x ^ y) + seed) & 255);
        }
        return image;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        initializeMetadata();
        ImageLoader::setDecodeObserver(recordDecode);
        // 12 pictures of 12 megapixels would be slow to write; use 6 of 4000 x 3000.
        for (int i = 0; i < 6; ++i)
            QVERIFY(pattern(4000, 3000, i * 40).save(m_dir.filePath(QStringLiteral("p%1.jpg").arg(i)), "JPEG", 90));
        for (int i = 0; i < 300; ++i)
            QVERIFY(pattern(16, 16, i).save(m_dir.filePath(QStringLiteral("small%1.png").arg(i, 3, 10, QLatin1Char('0')))));
    }

    void windowStartup()
    {
        QElapsedTimer timer;
        // What Qt itself costs for the first window, so that Revelio's share shows.
        timer.start();
        {
            QMainWindow bare;
            bare.menuBar()->addMenu(QStringLiteral("File"));
            bare.show();
            QCoreApplication::processEvents();
        }
        const qint64 qtShare = timer.elapsed();
        QList<qint64> times;
        for (int i = 0; i < 5; ++i) {
            timer.start();
            MainWindow window;
            window.show();
            QCoreApplication::processEvents();
            times << timer.elapsed();
        }
        std::sort(times.begin(), times.end());
        qInfo("first plain Qt window: %lld ms; Revelio window: median %lld ms (best %lld, worst %lld)",
              qtShare, times.at(2), times.first(), times.last());
        QVERIFY2(times.at(2) < 3000, "The window takes far too long to appear");
    }

    void decodeAtScreenSize()
    {
        qint64 total = 0;
        QElapsedTimer timer;
        for (int i = 0; i < 6; ++i) {
            timer.start();
            const LoadResult r = ImageLoader::decode(m_dir.filePath(QStringLiteral("p%1.jpg").arg(i)),
                                                     QSize(1600, 1000), 0, true);
            total += timer.elapsed();
            QVERIFY(!r.image.isNull());
            QVERIFY(r.image.width() <= 2000);
        }
        qInfo("12 MP JPEG at screen size: %lld ms each", total / 6);
        QVERIFY(total / 6 < 3000);
    }

    void decodeAtFullSize()
    {
        QElapsedTimer timer;
        timer.start();
        const LoadResult r = ImageLoader::decode(m_dir.filePath("p0.jpg"), QSize(), 0, false);
        qInfo("12 MP JPEG at full size: %lld ms", timer.elapsed());
        QVERIFY(!r.image.isNull());
        QVERIFY(timer.elapsed() < 8000);
    }

    // A folder holding copies of the large pictures only, so that their order is known.
    QStringList pictureFolder(const QTemporaryDir &dir, int count) const
    {
        QStringList files;
        for (int i = 0; i < count; ++i) {
            files << dir.filePath(QStringLiteral("s%1.jpg").arg(i));
            if (!QFile::exists(files.last()))
                QFile::copy(m_dir.filePath(QStringLiteral("p%1.jpg").arg(i % 6)), files.last());
        }
        return files;
    }

    static QString status(MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>("status")->text();
    }

    // Next, after giving the preload of the next picture time to finish.
    void navigation_data()
    {
        QTest::addColumn<bool>("corrected");
        QTest::newRow("plain") << false;
        QTest::newRow("colors corrected") << true; // preloads make the display copy too
    }
    void navigation()
    {
        QFETCH(bool, corrected);
        QSettings settings;
        settings.setValue("colorVision/type", corrected ? int(ColorVision::Type::Deutan) : 0);
        settings.setValue("colorVision/on", corrected);
        const auto restore = qScopeGuard([] {
            QSettings().remove("colorVision");
            ColorVision::setDisplay({});
        });
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 6);
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.open({files.first()});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.first(), 15000);
        auto *next = window.findChild<QAction *>("next");
        QList<qint64> times;
        QElapsedTimer timer;
        for (int i = 1; i < 6; ++i) {
            QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(i), true) > 0, 15000);
            QTest::qWait(20); // the finished decode reaches the cache
            const int before = decodeCount(files.at(i));
            timer.start();
            next->trigger();
            QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(i), 15000);
            times << timer.elapsed();
            QCOMPARE(decodeCount(files.at(i)), before); // shown from the cache
            QCOMPARE(view->displayImage().isNull(), !corrected); // with its display copy made
        }
        std::sort(times.begin(), times.end());
        qInfo("next image (12 MP, preloaded%s): median %lld ms, worst %lld ms",
              corrected ? ", colors corrected" : "", times.at(2), times.last());
        QVERIFY(times.last() < 10000);
    }

    // Next while the preload of that very picture is still decoding.
    void nextDuringPreload()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        MainWindow window;
        const ReleaseOnExit releaseFirst; // destroyed before the window
        window.resize(1200, 800);
        window.show();
        holdNextDecode(files.at(1));
        window.open({files.at(0)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(1)), 15000); // the preload, held
        QElapsedTimer timer;
        timer.start();
        window.findChild<QAction *>("next")->trigger();
        QTest::qWait(50);
        release();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(1), 15000);
        qInfo("next image while its preload runs: %lld ms (50 ms of it held on purpose)", timer.elapsed());
        QTest::qWait(200);
        QCOMPARE(decodeCount(files.at(1)), 1);
    }

    // A launch decodes its picture while the window is built; the window takes that
    // decode over instead of starting its own, whether it has finished or not.
    void launchDecodeIsTakenOver()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        {
            holdNextDecode(files.at(0)); // still running when the window asks
            ImageLoader::decodeAhead(files.at(0), QSize(4096, 4096));
            MainWindow window;
            const ReleaseOnExit releaseFirst;
            window.resize(1200, 800);
            window.show();
            window.open({files.at(0)});
            QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(0)), 15000);
            QTest::qWait(50);
            release();
            auto *view = window.findChild<ImageView *>();
            QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
            QTest::qWait(200);
            QCOMPARE(decodeCount(files.at(0)), 1);
        }
        {
            const int before = decodeCount(files.at(1)); // the first window preloaded it
            ImageLoader::decodeAhead(files.at(1), QSize(4096, 4096)); // finished first
            QTRY_COMPARE_WITH_TIMEOUT(decodeCount(files.at(1), true), before + 1, 15000);
            QTest::qWait(20); // its result reaches the main thread
            MainWindow window;
            window.resize(1200, 800);
            window.show();
            QElapsedTimer timer;
            timer.start();
            window.open({files.at(1)});
            auto *view = window.findChild<ImageView *>();
            QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(1), 15000);
            qInfo("a launch's picture decoded ahead is on screen %lld ms after the window opens it",
                  timer.elapsed());
            QTest::qWait(200);
            QCOMPARE(decodeCount(files.at(1)), before + 1);
        }
    }

    // Watching the file on screen changes with every Next, and on macOS changing what is
    // watched now and then blocks for over 100 ms: it is done on another thread.
    void fileWatchIsOffTheMainThread()
    {
        MainWindow window;
        for (const QFileSystemWatcher *watcher : window.findChildren<QFileSystemWatcher *>())
            QVERIFY(watcher->thread() != window.thread());
        QVERIFY(window.findChild<FileWatcher *>());
    }

    // A file opened from Finder waits a moment for the rest of a selection; its picture
    // is decoded meanwhile, and only once.
    void finderFileIsDecodedWhileTheSelectionArrives()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        MainWindow window;
        const ReleaseOnExit releaseFirst;
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        holdNextDecode(files.at(1));
        QElapsedTimer timer;
        timer.start();
        QFileOpenEvent event(files.at(1));
        QCoreApplication::sendEvent(qApp, &event);
        QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(1)), 100); // before the 150 ms wait ends
        qInfo("a file from Finder starts decoding %lld ms after it arrives", timer.elapsed());
        release();
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(1), 15000);
        QTest::qWait(200);
        QCOMPARE(decodeCount(files.at(1)), 1);
    }

    // Preloads queued when the cache is cleared do not keep those files from being
    // preloaded again, and what is preloaded then serves a load.
    void clearingTheCacheLetsQueuedFilesPreloadAgain()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 2);
        const QSize bound(1280, 800);
        ImageLoader loader;
        const ReleaseOnExit releaseFirst;
        holdNextDecode(files.at(0));
        loader.preload(files, bound); // files[0] runs and is held, files[1] waits its turn
        QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(0)), 15000);
        loader.clearCache();
        loader.preload({files.at(1)}, bound);
        release();
        QTRY_COMPARE_WITH_TIMEOUT(decodeCount(files.at(1), true), 1, 15000);
        QTest::qWait(50); // the result reaches this thread and the cache
        QSignalSpy loaded(&loader, &ImageLoader::loaded);
        loader.load(files.at(1), bound);
        QTRY_COMPARE(loaded.count(), 1);
        QCOMPARE(decodeCount(files.at(1)), 1);
    }

    // Two loaders asking for the launch's picture before its early decode is done: one
    // takes the decode over, the other decodes for itself, and both deliver.
    void launchDecodeServesOneLoaderAndNotTheOtherOnly()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 1);
        const QSize bound(1280, 800);
        ImageLoader first;
        ImageLoader second;
        const ReleaseOnExit releaseFirst;
        holdNextDecode(files.at(0));
        ImageLoader::decodeAhead(files.at(0), QSize(4096, 4096));
        QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(0)), 15000);
        QSignalSpy firstLoaded(&first, &ImageLoader::loaded);
        QSignalSpy secondLoaded(&second, &ImageLoader::loaded);
        first.load(files.at(0), bound);
        second.load(files.at(0), bound);
        QTRY_COMPARE_WITH_TIMEOUT(secondLoaded.count(), 1, 15000);
        release();
        QTRY_COMPARE_WITH_TIMEOUT(firstLoaded.count(), 1, 15000);
    }

    // A launch that ends up showing another picture drops the early decode.
    void launchDecodeOfAnotherPicture()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        ImageLoader::decodeAhead(files.at(2), QSize(4096, 4096));
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.open({files.at(0)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
        window.findChild<QAction *>("last")->trigger(); // files[2], decoded normally
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(2), 15000);
    }

    // Jumping to a picture that is not a neighbor while a neighbor's preload runs: the
    // picture asked for must not wait for the preload.
    void jumpDuringPreload()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 8);
        MainWindow window;
        const ReleaseOnExit releaseFirst; // destroyed before the window
        window.resize(1200, 800);
        window.show();
        holdNextDecode(files.at(4));
        window.open({files.at(3)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(3), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(4)), 15000); // the preload, held
        QElapsedTimer timer;
        timer.start();
        window.findChild<QAction *>("first")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 5000);
        qInfo("first image while a neighbor's preload runs: %lld ms", timer.elapsed());
        QVERIFY(decodeRunning(files.at(4))); // still held
    }

    // Preloading reaches two pictures ahead in the direction of travel, and one behind.
    void preloadFollowsTravel()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 10);
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.open({files.at(5)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(5), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(7), true) > 0, 15000); // forward at first
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(4), true) > 0, 15000);
        QCOMPARE(decodeCount(files.at(3)), 0);
        window.findChild<QAction *>("previous")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(4), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(2), true) > 0, 15000); // backward now
        QCOMPARE(decodeCount(files.at(8)), 0);
    }

    // A file opened in a folder whose scan ends after the picture is on screen.
    void preloadAfterScan()
    {
        QTemporaryDir dir;
        const QString opened = dir.filePath("a.png");
        QVERIFY(pattern(64, 48, 1).save(opened));
        // Sorting by dimensions reads every file, which keeps the scan busy for a while.
        for (int i = 0; i < 1500; ++i)
            QFile::copy(m_dir.filePath(QStringLiteral("small%1.png").arg(i % 300, 3, 10, QLatin1Char('0'))),
                        dir.filePath(QStringLiteral("b%1.png").arg(i, 4, 10, QLatin1Char('0'))));
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.setSort(SortKey::Dimensions, false);
        auto *view = window.findChild<ImageView *>();
        QString statusWhenShown;
        connect(view, &ImageView::zoomChanged, &window, [&] {
            if (statusWhenShown.isEmpty() && view->path() == opened)
                statusWhenShown = status(window);
        });
        window.open({opened});
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), opened, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(status(window).contains("of 1501"), 30000);
        if (!statusWhenShown.startsWith("1 of 1 "))
            QSKIP("The folder scan ended before the picture was shown");
        QTRY_VERIFY_WITH_TIMEOUT(decodeCountIn(dir.path(), opened) > 0, 1500);
    }

    // Making the window larger at fit zoom.
    void resizeAtFit()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.fitForThisRun();
        window.open({files.at(0)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(1), true) > 0, 15000);
        const int before = view->image().width();
        window.resize(2400, 1600);
        QTest::qWait(1500);
        qInfo("buffer width at fit: %d before the resize, %d after (the file is 4000 wide)", before,
              view->image().width());
        QElapsedTimer timer;
        timer.start();
        window.findChild<QAction *>("next")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(1), 15000);
        qInfo("next image after the resize: %lld ms", timer.elapsed());
        QCOMPARE(decodeCount(files.at(0), false, true), 0);
    }

    // A resize that is undone at once decodes nothing, and zooming in later still gets
    // the full image.
    void resizeUndoneThenZoomIn()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.fitForThisRun();
        window.open({files.at(0)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(2), true) > 0, 15000); // the preloads are done
        const int before = decodeCount(files.at(0));
        window.resize(2400, 1600);
        QCoreApplication::processEvents();
        window.resize(1200, 800);
        QCoreApplication::processEvents();
        QTest::qWait(300);
        QCOMPARE(decodeCount(files.at(0)), before);
        window.findChild<QAction *>("actualSize")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(0), true, true) > 0, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(view->image().width(), 4000, 15000);
    }

    // A resize in many steps decodes once, after the last step.
    void resizeInStepsDecodesOnce()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.fitForThisRun();
        window.open({files.at(0)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(2), true) > 0, 15000);
        const int before = decodeCount(files.at(0));
        for (int step = 1; step <= 12; ++step) { // 600 ms of dragging, a step every 50 ms
            window.resize(1200 + step * 100, 800 + step * 60);
            QTest::qWait(50);
        }
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(0), true) > before, 15000);
        QTest::qWait(400);
        QCOMPARE(decodeCount(files.at(0)), before + 1);
    }

    // Zooming in decodes the full image; the neighbors queued for preloading are kept.
    void zoomInKeepsPreloads()
    {
        QTemporaryDir dir;
        const QStringList files = pictureFolder(dir, 3);
        MainWindow window;
        const ReleaseOnExit releaseFirst;
        window.resize(1200, 800);
        window.show();
        holdNextDecode(files.at(1)); // so that the preload of files[2] is still queued
        window.open({files.at(0)});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.at(0), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeRunning(files.at(1)), 15000);
        window.findChild<QAction *>("actualSize")->trigger();
        QTest::qWait(50);
        release();
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(0), true, true) > 0, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(2), true) > 0, 3000);
        QCOMPARE(view->image().width(), 4000);
    }

    // Holding the arrow key: about 30 steps a second over nine photo-like pictures. The folder
    // holds more, so that the last one is not the first one's neighbor (preloaded).
    void keyRepeat()
    {
        QTemporaryDir dir;
        QStringList files;
        for (int i = 0; i < 16; ++i) {
            files << dir.filePath(QStringLiteral("k%1.jpg").arg(i, 2, 10, QLatin1Char('0')));
            if (i < 2)
                QVERIFY(photoLike(4000, 3000, quint32(i + 1)).save(files.last(), "JPEG", 90));
            else
                QVERIFY(QFile::copy(files.at(i % 2), files.last()));
        }
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.open({files.first()});
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), files.first(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(decodeCount(files.at(1), true) > 0, 15000);
        auto *next = window.findChild<QAction *>("next");
        constexpr int kSteps = 9;
        const QString target = files.at(kSteps);
        QSet<QString> shown;
        qint64 lastPress = 0;
        qint64 lastShown = -1;
        QElapsedTimer timer;
        timer.start();
        const auto watch = [&] {
            shown.insert(view->path());
            if (lastShown < 0 && view->path() == target)
                lastShown = timer.elapsed();
            return lastShown >= 0;
        };
        for (int i = 1; i <= kSteps; ++i) {
            lastPress = timer.elapsed();
            next->trigger();
            QElapsedTimer step;
            step.start();
            while (step.elapsed() < 33) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
                watch();
            }
        }
        QVERIFY(QTest::qWaitFor(watch, 15000));
        shown.remove(files.first());
        shown.remove(target);
        qInfo("key repeat over %d pictures: the last one shows %lld ms after its key; %lld of the %d "
              "on the way were seen", kSteps, lastShown - lastPress, qint64(shown.size()), kSteps - 1);
    }

    // What a pan step costs on the GUI thread before painting, with the File List open
    // over a folder of 300 files, compared with a bare view.
    // Painting a frame at fit, still and in the middle of the browsing fade, which also
    // blends the previous picture over the new one.
    void paintDuringFade()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("p.jpg");
        QVERIFY(photoLike(6000, 4000, 3).save(path, "JPEG", 90));
        ImageView view;
        view.resize(2560, 1440);
        view.setTransitions(true, 100000); // every render below is mid-fade
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        const qreal dpr = view.devicePixelRatioF();
        QImage target((QSizeF(view.size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
        target.setDevicePixelRatio(dpr);
        const auto perFrame = [&] {
            QElapsedTimer timer;
            QList<qint64> times;
            for (int i = 0; i < 9; ++i) {
                timer.start();
                view.render(&target);
                times << timer.nsecsElapsed();
            }
            std::sort(times.begin(), times.end());
            return times.at(times.size() / 2) / 1e6;
        };
        const LoadResult first = ImageLoader::decode(path, QSize(2560, 1536), 0, false);
        view.setImage(first);
        const double still = perFrame();
        LoadResult second = first;
        second.path = path + QStringLiteral(".next");
        view.setImage(second);
        auto *fade = view.findChild<QVariantAnimation *>();
        QVERIFY(fade && fade->state() == QAbstractAnimation::Running);
        qInfo("paint at fit, %dx%d device pixels: %.2f ms still, %.2f ms during the fade",
              target.width(), target.height(), still, perFrame());
    }

    void panCost()
    {
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.open({m_dir.filePath("small000.png")});
        auto *view = window.findChild<ImageView *>();
        QTRY_VERIFY_WITH_TIMEOUT(view->hasImage(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(status(window).contains("of 306"), 15000);
        window.findChild<QDockWidget *>("filelist")->show();
        QTest::qWait(200);
        view->setZoomPercent(4000);
        const auto perStep = [](ImageView *target) {
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < 2000; ++i)
                target->panBy(QPointF(i % 2 ? 3 : -3, 0));
            return timer.nsecsElapsed() / 2000.0 / 1000.0;
        };
        const double inWindow = perStep(view);
        ImageView bare;
        bare.resize(1200, 800);
        LoadResult result;
        result.path = "bare";
        result.image = pattern(16, 16, 0);
        bare.setImage(result);
        bare.setZoomPercent(4000);
        qInfo("pan step: %.1f µs in the window with the File List open, %.1f µs on a bare view",
              inWindow, perStep(&bare));
    }

    // The File List over a folder of 20,000 files: opening it, stepping, and a rescan
    // that changes one file.
    void largeFileList()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 20000; ++i)
            QFile::copy(m_dir.filePath(QStringLiteral("small%1.png").arg(i % 300, 3, 10, QLatin1Char('0'))),
                        dir.filePath(QStringLiteral("f%1.png").arg(i, 5, 10, QLatin1Char('0'))));
        {
            MainWindow closed; // the same folder with the File List closed
            closed.resize(1200, 800);
            closed.show();
            QElapsedTimer timer;
            timer.start();
            closed.open({dir.filePath("f00000.png")});
            QTRY_VERIFY_WITH_TIMEOUT(status(closed).contains("of 20000"), 30000);
            qInfo("open 20,000 files with the File List closed: %lld ms to count them", timer.elapsed());
        }
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        window.findChild<QAction *>("fileList")->trigger();
        auto *dock = window.findChild<QDockWidget *>(QStringLiteral("filelist"));
        QTRY_VERIFY(dock->isVisible());
        auto *list = dock->findChild<QListWidget *>();
        QElapsedTimer timer;
        timer.start();
        window.open({dir.filePath("f00000.png")});
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 20000, 30000);
        qInfo("open 20,000 files with the File List open: %lld ms to list them", timer.elapsed());
        auto *view = window.findChild<ImageView *>();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), dir.filePath("f00000.png"), 15000);
        QTest::qWait(1500); // the changes from making the files above arrive and pass
        timer.restart();
        window.findChild<QAction *>("next")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(view->path(), dir.filePath("f00001.png"), 15000);
        qInfo("next with the File List open: %lld ms", timer.elapsed());
        QFile::remove(dir.filePath("f19999.png"));
        timer.restart();
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 19999, 30000);
        qInfo("a file removed: the list follows %lld ms later (watcher delay included)", timer.elapsed());
    }

    void largeFolders()
    {
        QElapsedTimer timer;
        timer.start();
        const QStringList files = Playlist::scanDirectory(m_dir.path(), SortKey::Name, false);
        qInfo("scan and sort %lld files: %lld ms", qint64(files.size()), timer.elapsed());
        QCOMPARE(files.size(), 306);
        timer.restart();
        QStringList copy = files;
        Playlist::sort(copy, SortKey::Dimensions, false);
        qInfo("sort by dimensions: %lld ms", timer.elapsed());
        timer.restart();
        Playlist::sort(copy, SortKey::Dimensions, true);
        qInfo("sort by dimensions again, as a rescan does: %lld ms", timer.elapsed());
        timer.restart();
        const auto similar = Duplicates::similar(files.mid(6), 6);
        qInfo("compare 300 small images: %lld ms (%lld groups)", timer.elapsed(), qint64(similar.size()));
        QVERIFY(timer.elapsed() < 20000);
    }

    void cleanup()
    {
        release(); // a failed test must not leave a decode waiting
    }

    void cleanupTestCase()
    {
        QThreadPool::globalInstance()->waitForDone();
        ImageLoader::setDecodeObserver(nullptr);
    }
};

QTEST_MAIN(BenchTest)
#include "tst_bench.moc"
