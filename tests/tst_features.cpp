// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "dialogs.h"
#include "fileops.h"
#include "imageloader.h"
#include "imageview.h"
#include "mainwindow.h"
#include "metadata.h"
#include "playlist.h"
#include "tools.h"

#include <QAction>
#include <QClipboard>
#include <QDataStream>
#include <QDateTime>
#include <QThread>
#include <QFile>
#include <QTimer>
#include <QSpinBox>
#include <QPushButton>
#include <QImageReader>
#include <QDialogButtonBox>
#include <QImageWriter>
#include <QLabel>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

class FeatureTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    static QImage solid(int width, int height, const QColor &color)
    {
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(color);
        return image;
    }

    static QString status(const MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>(QStringLiteral("status"))->text();
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        QSettings().clear();
        initializeMetadata();
    }

    void cleanupTestCase() { QSettings().clear(); }

    void decodesReducedWithOrientation()
    {
        // Shown as 20x40 after rotation; the bound applies to what is shown.
        const LoadResult result =
            ImageLoader::decode(QStringLiteral(TEST_DATA_DIR "/orientation6.jpg"), QSize(100, 10));
        QCOMPARE(result.size(), QSize(20, 40));
        QCOMPARE(result.image.size(), QSize(5, 10));
        QVERIFY(result.isReduced());
    }

    void reducesFormatsThatCannotScaleThemselves()
    {
        const LoadResult result = ImageLoader::decode(QStringLiteral(TEST_DATA_DIR "/bigpages.tiff"),
                                                      QSize(300, 300));
        QCOMPARE(result.size(), QSize(3000, 2000));
        QCOMPARE(result.image.size(), QSize(300, 200));
        QCOMPARE(result.image.pixelColor(5, 5), QColor(Qt::red));
    }

    void cachesWithinLimit()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("a.png");
        QVERIFY(solid(600, 600, Qt::red).save(path)); // about 1.4 MB decoded
        ImageLoader loader;
        QSignalSpy spy(&loader, &ImageLoader::loaded);
        loader.load(path);
        QVERIFY(spy.wait());
        QCOMPARE(loader.cachedCount(), 1);
        loader.setCacheLimit(1);
        QCOMPARE(loader.cachedCount(), 0);
        loader.setCacheLimit(8);
        loader.preload({path}, QSize(100, 100));
        QTRY_COMPARE(loader.cachedCount(), 1);
        loader.clearCache();
        QCOMPARE(loader.cachedCount(), 0);
    }

    void requestsFullResolutionOnlyWhenNeeded()
    {
        LoadResult result;
        result.image = solid(500, 500, Qt::black);
        result.fullSize = QSize(4000, 4000);
        ImageView view;
        view.resize(400, 400);
        QSignalSpy spy(&view, &ImageView::fullResolutionNeeded);
        view.setImage(result);
        QCOMPARE(spy.count(), 0);
        view.actualSize();
        view.zoomIn();
        QCOMPARE(spy.count(), 1);
        view.replacePixels(solid(4000, 4000, Qt::black));
        QCOMPARE(view.imageSize(), QSize(4000, 4000));
    }

    void fitsWidthAndHeight()
    {
        LoadResult result;
        result.image = solid(1000, 2000, Qt::black);
        ImageView view;
        view.resize(500, 500);
        view.setImage(result);
        const double dpr = view.devicePixelRatioF();
        view.fitToWidth();
        QCOMPARE(view.zoom(), 0.5 * dpr);
        // Starts at the top edge.
        QCOMPARE(view.imageTransform().map(QPointF(0, 0)).y(), 0.0);
        view.fitToHeight();
        QCOMPARE(view.zoom(), 0.25 * dpr);
        view.setZoomPercent(200);
        QCOMPARE(view.zoom(), 2.0);
    }

    void rendersTransformedCopy()
    {
        LoadResult result;
        result.image = solid(4, 2, Qt::blue);
        result.image.setPixelColor(0, 0, Qt::red);
        ImageView view;
        view.setImage(result);
        view.rotateClockwise();
        const QImage rotated = view.renderedImage();
        QCOMPARE(rotated.size(), QSize(2, 4));
        QCOMPARE(rotated.pixelColor(1, 0), QColor(Qt::red));
        view.resetTransform();
        QCOMPARE(view.renderedImage(), result.image);
    }

    void fileOperationsNeverOverwrite()
    {
        QTemporaryDir dir, other;
        const QString a = dir.filePath("a.png");
        QVERIFY(solid(2, 2, Qt::red).save(a));
        QVERIFY(solid(2, 2, Qt::blue).save(dir.filePath("b.png")));
        QVERIFY(!FileOps::rename(a, "b.png").isEmpty());
        QVERIFY(!FileOps::rename(a, "../x.png").isEmpty());
        QString renamed, copy, moved;
        QCOMPARE(FileOps::rename(a, "c.png", &renamed), QString());
        QCOMPARE(FileOps::copyTo(renamed, other.path(), &copy), QString());
        QCOMPARE(FileOps::copyTo(renamed, other.path(), &copy), QString());
        QCOMPARE(copy, other.filePath("c (1).png"));
        QCOMPARE(FileOps::moveTo(renamed, other.path(), &moved), QString());
        QCOMPARE(moved, other.filePath("c (2).png"));
        QVERIFY(!QFile::exists(renamed));
        QCOMPARE(FileOps::permanentlyDelete(moved), QString());
        QVERIFY(!QFile::exists(moved));
    }

    void savesAtomically()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath("out.jpg");
        QCOMPARE(FileOps::save(solid(8, 8, Qt::green), target), QString());
        QCOMPARE(QImage(target).size(), QSize(8, 8));
        const qint64 size = QFileInfo(target).size();
        QVERIFY(!FileOps::save(QImage(), target).isEmpty());
        QCOMPARE(QFileInfo(target).size(), size); // untouched after a failure
        QVERIFY(!FileOps::save(solid(8, 8, Qt::green), dir.filePath("out.nope")).isEmpty());
    }

    void scansFiltersAndSorts()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("sub"));
        QVERIFY(solid(10, 10, Qt::red).save(dir.filePath("big.png")));
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("small.png")));
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("sub/deep.png")));

        ScanOptions options;
        QCOMPARE(Playlist::scanDirectory(dir.path(), options).size(), 2);
        options.recursive = true;
        QCOMPARE(Playlist::scanDirectory(dir.path(), options).size(), 3);
        options.recursive = false;
        options.key = SortKey::Dimensions;
        const QStringList files = Playlist::scanDirectory(dir.path(), options);
        QCOMPARE(files.first(), dir.filePath("small.png"));

        Playlist list;
        list.set(files);
        list.setFilter("BIG");
        QCOMPARE(list.count(), 1);
        list.setFilter(QString());
        QCOMPARE(list.count(), 2);
        list.setWraps(false);
        list.last();
        list.next();
        QCOMPARE(list.index(), 1);
        list.random();
        QCOMPARE(list.index(), 0);
    }

    void findsDuplicates()
    {
        QTemporaryDir dir;
        QImage gradient(64, 64, QImage::Format_RGB32);
        for (int x = 0; x < 64; ++x)
            for (int y = 0; y < 64; ++y)
                gradient.setPixel(x, y, qRgb(255 - x * 4, 255 - x * 4, 255 - x * 4));
        QVERIFY(gradient.save(dir.filePath("a.png")));
        QVERIFY(QFile::copy(dir.filePath("a.png"), dir.filePath("b.png")));
        QVERIFY(gradient.scaled(32, 32).save(dir.filePath("c.png")));
        QVERIFY(gradient.transformed(QTransform().scale(-1, 1)).save(dir.filePath("d.png")));
        const QStringList files = Playlist::scanDirectory(dir.path(), SortKey::Name, false);

        QCOMPARE(Duplicates::exact(files),
                 Duplicates::Groups({{dir.filePath("a.png"), dir.filePath("b.png")}}));
        const Duplicates::Groups similar = Duplicates::similar(files, 6);
        QCOMPARE(similar.size(), 1);
        QCOMPARE(similar.first().size(), 3); // the mirrored image differs
    }

    void countsHistogram()
    {
        const Histogram histogram = Histogram::of(solid(10, 10, QColor(255, 0, 0)));
        QCOMPARE(histogram.red[255], 100u);
        QCOMPARE(histogram.green[0], 100u);
    }

    void readsExif()
    {
#ifndef REVELIO_HAVE_EXIV2
        QSKIP("Built without Exiv2");
#endif
        const LoadResult result =
            ImageLoader::decode(QStringLiteral(TEST_DATA_DIR "/exif.jpg"));
        QString make;
        bool location = false;
        for (const auto &row : result.metadata) {
            if (row.second == "RevelioCam")
                make = row.second;
            location |= row.first == "Location";
        }
        QCOMPARE(make, QStringLiteral("RevelioCam"));
        QVERIFY(location);
    }

    void detectsShortcutConflicts()
    {
        QCOMPARE(SettingsDialog::conflict({{"a", {QKeySequence("F")}}, {"b", {QKeySequence("G")}}}),
                 QString());
        QVERIFY(!SettingsDialog::conflict({{"a", {QKeySequence("F")}}, {"b", {QKeySequence("F")}}})
                     .isEmpty());
    }

    void defaultShortcutsDoNotConflict()
    {
        MainWindow window;
        QList<QPair<QString, QList<QKeySequence>>> shortcuts;
        const auto actions = window.findChildren<QAction *>();
        for (QAction *action : actions) {
            if (!action->objectName().isEmpty())
                shortcuts.append({action->objectName(), action->shortcuts()});
        }
        QVERIFY(shortcuts.size() > 30);
        QCOMPARE(SettingsDialog::conflict(shortcuts), QString());
    }

    void followsFolderChanges()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_COMPARE(status(window), QStringLiteral("1 of 2   100%"));
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("c.png")));
        QTRY_COMPARE(status(window), QStringLiteral("1 of 3   100%"));
        QVERIFY(QFile::remove(dir.filePath("a.png"))); // the one on screen
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("b.png - Revelio"));
        QTRY_COMPARE(status(window), QStringLiteral("1 of 2   100%"));
    }

    void copiesImageAtFullResolution()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("large.png");
        QVERIFY(solid(3000, 2000, Qt::red).save(path));
        MainWindow window;
        window.show();
        window.open({path});
        auto *view = window.findChild<ImageView *>();
        QTRY_VERIFY(view->hasImage());
        QVERIFY(view->image().width() < 3000); // decoded for the screen only
        window.findChild<QAction *>("copyImage")->trigger();
        QTRY_COMPARE(QApplication::clipboard()->image().size(), QSize(3000, 2000));
    }

    void releasesImageOnClose()
    {
        QTemporaryDir dir;
        QVERIFY(solid(40, 40, Qt::red).save(dir.filePath("a.png")));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(window.findChild<ImageView *>()->hasImage());
        window.findChild<QAction *>("closeImage")->trigger();
        QVERIFY(!window.findChild<ImageView *>()->hasImage());
    }

    void readsTiffPages()
    {
        if (!QImageReader::supportedImageFormats().contains("tiff"))
            QSKIP("TIFF plugin is not installed");
        const QString path = QStringLiteral(TEST_DATA_DIR "/pages.tiff");
        const LoadResult first = ImageLoader::decode(path);
        QCOMPARE(first.pageCount, 2);
        QCOMPARE(first.size(), QSize(30, 20));
        QCOMPARE(ImageLoader::decode(path, QSize(), 1).size(), QSize(10, 10));

        MainWindow window;
        window.show();
        window.open({path});
        QTRY_VERIFY(status(window).contains("page 1/2"));
        window.findChild<QAction *>("nextPage")->trigger();
        QTRY_VERIFY(status(window).contains("page 2/2"));
    }

    void pausesAndStepsAnimation()
    {
        LoadResult result = ImageLoader::decode(QStringLiteral(TEST_DATA_DIR "/anim.gif"));
        ImageView view;
        view.setImage(result);
        auto color = [&view] { return view.image().pixelColor(0, 0); };
        view.togglePause();
        QTest::qWait(300);
        const QColor paused = color();
        QTest::qWait(350);
        QCOMPARE(color(), paused);
        view.nextFrame();
        QTRY_VERIFY(color() != paused);
    }

    void appliesCustomShortcutsAndBackground()
    {
        QSettings().setValue("shortcuts/next", "N");
        {
            MainWindow window;
            QCOMPARE(window.findChild<QAction *>("next")->shortcut(), QKeySequence("N"));
        }
        QSettings().remove("shortcuts");
        MainWindow window;
        QCOMPARE(window.findChild<QAction *>("next")->shortcuts().size(), 2);
    }

    void savesPreferences()
    {
        MainWindow window;
        QTimer poll;
        connect(&poll, &QTimer::timeout, this, [] {
            const auto widgets = QApplication::topLevelWidgets();
            for (QWidget *widget : widgets) {
                auto *dialog = qobject_cast<SettingsDialog *>(widget);
                if (dialog && dialog->isVisible()) {
                    dialog->findChild<QSpinBox *>("slideshow/interval")->setValue(9);
                    dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                }
            }
        });
        poll.start(50);
        window.findChild<QAction *>("preferences")->trigger();
        QCOMPARE(QSettings().value("slideshow/interval").toInt(), 9);
        QVERIFY(!QSettings().contains("shortcuts/next")); // untouched keys are not stored
    }

    void comparesWithLinkedZoom()
    {
        QTemporaryDir dir;
        QVERIFY(solid(2000, 2000, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(2000, 2000, Qt::blue).save(dir.filePath("b.png")));
        CompareDialog dialog(dir.filePath("a.png"), dir.filePath("b.png"));
        dialog.show();
        const auto views = dialog.findChildren<ImageView *>();
        QCOMPARE(views.size(), 2);
        QTRY_VERIFY(views[0]->hasImage() && views[1]->hasImage());
        views[0]->setZoomPercent(150);
        QCOMPARE(views[1]->zoom(), 1.5);
    }

    void ignoresFramesOfReplacedAnimation()
    {
        ImageView view;
        view.resize(200, 200);
        view.setImage(ImageLoader::decode(QStringLiteral(TEST_DATA_DIR "/anim.gif")));
        QTest::qWait(250); // let frames queue up without processing the next switch
        QThread::msleep(250);
        LoadResult still;
        still.image = solid(8, 8, Qt::green);
        view.setImage(still);
        QTest::qWait(300);
        QCOMPARE(view.image().pixelColor(0, 0), QColor(Qt::green));
    }

    void readsMetadataFromUnicodePath()
    {
#ifndef REVELIO_HAVE_EXIV2
        QSKIP("Built without Exiv2");
#endif
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("ছবি – ünïcode 画像.jpg"));
        QVERIFY(QFile::copy(QStringLiteral(TEST_DATA_DIR "/exif.jpg"), path));
        const LoadResult result = ImageLoader::decode(path);
        QCOMPARE(result.error, QString());
        bool camera = false;
        for (const auto &row : result.metadata)
            camera |= row.second == QStringLiteral("RevelioCam");
        QVERIFY(camera);
    }

    void rejectsDecompressionBombs()
    {
        // A tiny file whose header claims 60000 x 60000 pixels.
        auto chunk = [](const QByteArray &type, const QByteArray &data) {
            QByteArray body = type + data, out;
            QDataStream stream(&out, QIODevice::WriteOnly);
            stream << quint32(data.size());
            stream.writeRawData(body.constData(), body.size());
            quint32 crc = 0xffffffffu;
            for (const char c : body) {
                crc ^= uchar(c);
                for (int i = 0; i < 8; ++i)
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
            }
            stream << quint32(crc ^ 0xffffffffu);
            return out;
        };
        QByteArray header;
        QDataStream stream(&header, QIODevice::WriteOnly);
        stream << quint32(60000) << quint32(60000) << quint8(8) << quint8(6) << quint8(0)
               << quint8(0) << quint8(0);
        QTemporaryDir dir;
        QFile file(dir.filePath("bomb.png"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray("\x89PNG\r\n\x1a\n", 8) + chunk("IHDR", header)
                   + chunk("IDAT", qCompress(QByteArray(1000, 0)).mid(4)) + chunk("IEND", {}));
        file.close();
        QImageReader::setAllocationLimit(1024);
        QVERIFY(!ImageLoader::decode(file.fileName()).error.isEmpty());
        QVERIFY(!ImageLoader::decode(file.fileName(), QSize(800, 600)).error.isEmpty());
    }

    void runsSlideshow()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        QSettings().setValue("slideshow/fullScreen", false);
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_COMPARE(status(window), QStringLiteral("1 of 2   100%"));
        window.startSlideshow(std::chrono::seconds(1));
        QTRY_COMPARE_WITH_TIMEOUT(status(window), QStringLiteral("2 of 2   100%"), 3000);
        window.stopSlideshow();
        QTest::qWait(1300);
        QCOMPARE(status(window), QStringLiteral("2 of 2   100%"));
    }
};

QTEST_MAIN(FeatureTest)
#include "tst_features.moc"
