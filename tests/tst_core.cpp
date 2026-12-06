// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "extraformats.h"
#include "filefacts.h"
#include "imageloader.h"
#include "imageview.h"
#include "metadata.h"
#include "playlist.h"

#include <QFile>
#include <QImageReader>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

class CoreTest : public QObject
{
    Q_OBJECT

    static QString data(const char *name)
    {
        return QStringLiteral(TEST_DATA_DIR "/") + QLatin1String(name);
    }

    static void write(const QString &path, const QByteArray &content)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
    }

private slots:
    void naturalSortAndScan()
    {
        QTemporaryDir dir;
        for (const char *name : {"img10.png", "img2.png", "IMG1.PNG", "notes.txt"})
            write(dir.filePath(name), "x");
        QStringList files = Playlist::scanDirectory(dir.path(), SortKey::Name, false);
        QCOMPARE(files, QStringList({dir.filePath("IMG1.PNG"), dir.filePath("img2.png"),
                                     dir.filePath("img10.png")}));
        files = Playlist::scanDirectory(dir.path(), SortKey::Name, true);
        QCOMPARE(files.first(), dir.filePath("img10.png"));
    }

    void sortsBySize()
    {
        QTemporaryDir dir;
        write(dir.filePath("a.png"), "xxx");
        write(dir.filePath("b.png"), "x");
        const QStringList files = Playlist::scanDirectory(dir.path(), SortKey::Size, false);
        QCOMPARE(files, QStringList({dir.filePath("b.png"), dir.filePath("a.png")}));
    }

    // Sorting by dimensions reads each file once; a rescan of unchanged files reads none.
    void sortingRemembersWhatItRead()
    {
        QTemporaryDir dir;
        for (const int width : {30, 10, 20})
            QVERIFY(QImage(width, 5, QImage::Format_RGB32).save(dir.filePath(QStringLiteral("w%1.png").arg(width))));
        const int before = FileFacts::reads;
        QStringList files = Playlist::scanDirectory(dir.path(), SortKey::Dimensions, false);
        QCOMPARE(files.first(), dir.filePath("w10.png"));
        QCOMPARE(FileFacts::reads - before, 3);
        files = Playlist::scanDirectory(dir.path(), SortKey::Dimensions, false);
        QCOMPARE(FileFacts::reads - before, 3);
        // A changed file is read again.
        QVERIFY(QImage(5, 5, QImage::Format_RGB32).save(dir.filePath("w30.png")));
        files = Playlist::scanDirectory(dir.path(), SortKey::Dimensions, false);
        QCOMPARE(FileFacts::reads - before, 4);
        QCOMPARE(files.first(), dir.filePath("w30.png"));
    }

    // Dimensions are those of the picture as shown: a photo stored on its side is upright.
    void dimensionsAreUpright()
    {
        const QString path = data("orientation6.jpg");
        const QSize stored = QImageReader(path).size();
        QVERIFY(stored.width() != stored.height());
        QCOMPARE(ExtraFormats::pictureSize(path), stored.transposed());
        QCOMPARE(ExtraFormats::pictureSize(path), ImageLoader::decode(path).image.size());
    }

    void navigationWrapsAndRemoves()
    {
        Playlist list;
        list.next();
        QCOMPARE(list.current(), QString());
        list.set({"a", "b", "c"}, "c");
        list.next();
        QCOMPARE(list.current(), QStringLiteral("a"));
        list.previous();
        QCOMPARE(list.current(), QStringLiteral("c"));
        list.removeCurrent(); // removing the last file wraps to the first
        QCOMPARE(list.current(), QStringLiteral("a"));
        list.removeCurrent();
        QCOMPARE(list.current(), QStringLiteral("b"));
        list.removeCurrent();
        QVERIFY(list.isEmpty());
        QCOMPARE(list.index(), -1);

        // Without wrapping, removing the last file stays at the end.
        list.setWraps(false);
        list.set({"a", "b", "c"}, "c");
        list.removeCurrent();
        QCOMPARE(list.current(), QStringLiteral("b"));
    }

    void appliesExifOrientation()
    {
        // Stored 40x20 with orientation 6, so it must be shown as 20x40.
        const LoadResult result = ImageLoader::decode(data("orientation6.jpg"));
        QCOMPARE(result.error, QString());
        QCOMPARE(result.size(), QSize(20, 40));
    }

    void detectsFormatFromContent()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("really-a-png.jpg");
        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(path, "PNG"));
        const LoadResult result = ImageLoader::decode(path);
        QCOMPARE(result.format, QByteArray("png"));
        QCOMPARE(result.size(), QSize(4, 4));
    }

    void detectsAnimation_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<bool>("animated");
        QTest::newRow("gif") << "anim.gif" << true;
        QTest::newRow("webp") << "anim.webp" << true;
        QTest::newRow("static gif") << "static.gif" << false;
    }

    void detectsAnimation()
    {
        QFETCH(QString, file);
        QFETCH(bool, animated);
        if (file.endsWith("webp") && !QImageReader::supportedImageFormats().contains("webp"))
            QSKIP("Qt Image Formats is not installed");
        const LoadResult result = ImageLoader::decode(data(qPrintable(file)));
        QCOMPARE(result.error, QString());
        QCOMPARE(result.animated, animated);
    }

    void loadsSvg()
    {
        const LoadResult result = ImageLoader::decode(data("shape.svg"));
        QCOMPARE(result.error, QString());
        QVERIFY(result.svg);
        QCOMPARE(result.size(), QSize(30, 10));
    }

    void reportsErrors()
    {
        QTemporaryDir dir;
        write(dir.filePath("broken.png"), "\x89PNG\r\n\x1a\ngarbage");
        QVERIFY(!ImageLoader::decode(dir.filePath("broken.png")).error.isEmpty());
        QVERIFY(!ImageLoader::decode(dir.filePath("missing.png")).error.isEmpty());
        QVERIFY(!ImageLoader::decode(dir.path()).error.isEmpty());
    }

    void deliversOnlyNewestRequest()
    {
        ImageLoader loader;
        QSignalSpy spy(&loader, &ImageLoader::loaded);
        loader.load(data("anim.gif"));
        loader.load(data("shape.svg"));
        loader.load(data("orientation6.jpg"));
        QVERIFY(spy.wait());
        QTest::qWait(100);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().value<LoadResult>().path, data("orientation6.jpg"));
    }

    void listsMetadata()
    {
        const auto rows = readMetadata(ImageLoader::decode(data("orientation6.jpg")));
        QVERIFY(rows.contains({"Dimensions", QStringLiteral("20 × 40")}));
    }

    void rotatesAndFlipsWithoutTouchingPixels()
    {
        // Left half red, right half blue.
        LoadResult result;
        result.image = QImage(100, 100, QImage::Format_RGB32);
        result.image.fill(Qt::blue);
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 50; ++x)
                result.image.setPixelColor(x, y, Qt::red);
        const QImage original = result.image;

        ImageView view;
        view.resize(200, 200);
        view.setImage(result);
        auto colorAt = [&view](int dx, int dy) {
            return view.grab().toImage().pixelColor(
                int((100 + dx) * view.devicePixelRatioF()),
                int((100 + dy) * view.devicePixelRatioF()));
        };
        const int off = int(25 / view.devicePixelRatioF());

        QCOMPARE(colorAt(-off, 0), QColor(Qt::red));
        view.rotateClockwise(); // red moves to the top
        QCOMPARE(colorAt(0, -off), QColor(Qt::red));
        view.flipVertical(); // red moves to the bottom
        QCOMPARE(colorAt(0, off), QColor(Qt::red));
        view.flipHorizontal(); // left/right flip keeps red at the bottom
        QCOMPARE(colorAt(0, off), QColor(Qt::red));
        view.rotateCounterClockwise();
        view.fitToWindow();
        QCOMPARE(result.image, original);
    }

    void zoomsAtCursorAndPans()
    {
        LoadResult result;
        result.image = QImage(2000, 2000, QImage::Format_RGB32);
        result.image.fill(Qt::black);
        ImageView view;
        view.resize(400, 400);
        view.setImage(result);

        const QPointF cursor(120, 250);
        const QPointF under = view.imageTransform().inverted().map(cursor);
        QWheelEvent wheel(cursor, cursor, QPoint(), QPoint(0, 960), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&view, &wheel);
        QVERIFY((view.imageTransform().map(under) - cursor).manhattanLength() < 0.5);

        const QPointF before = view.imageTransform().map(under);
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, QPoint(200, 200));
        QMouseEvent move(QEvent::MouseMove, QPointF(210, 205), QPointF(210, 205),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &move);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, QPoint(210, 205));
        QCOMPARE(view.imageTransform().map(under) - before, QPointF(10, 5));
    }

    void zoomAndRelease()
    {
        LoadResult result;
        result.image = QImage(2000, 1000, QImage::Format_RGB32);
        result.image.fill(Qt::black);
        ImageView view;
        view.resize(400, 400);
        view.setImage(result);
        const double fitted = view.zoom();
        QVERIFY(qFuzzyCompare(fitted, 400 * view.devicePixelRatioF() / 2000));
        view.zoomIn();
        QVERIFY(view.zoom() > fitted);
        view.actualSize();
        QCOMPARE(view.zoom(), 1.0);
        view.clear();
        QVERIFY(!view.hasImage());
    }
};

QTEST_MAIN(CoreTest)
#include "tst_core.moc"
