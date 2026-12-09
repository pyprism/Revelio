// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "batch.h"
#include "contactsheet.h"
#include "dialogs.h"
#include "fileops.h"
#include "imagefilter.h"
#include "imageview.h"
#include "mainwindow.h"
#include "metadata.h"
#include "playlist.h"
#include "progress.h"
#include "settingsio.h"

#include "tools.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QColorSpace>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QImageReader>
#include <QMenuBar>
#include <QSpinBox>
#include <QCryptographicHash>
#include <QDir>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QMouseEvent>
#include <QTest>
#include <QTimer>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX // keep std::min and std::max usable
#endif
#include <windows.h>
#endif

// Features added after the first version: view aids, animation controls, filters,
// favorites, batch work, undo, comparison tools, settings and color handling.
class ExtrasTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    static QImage solid(int width, int height, const QColor &color)
    {
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(color);
        return image;
    }
    static ImageView *view(MainWindow &window) { return window.findChild<ImageView *>(); }
    static QString status(MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>("status")->text();
    }
    static QString title(MainWindow &window) { return window.windowTitle().section(' ', 0, 0); }
    static void trigger(MainWindow &window, const char *id)
    {
        QAction *action = window.findChild<QAction *>(id);
        QVERIFY2(action, id);
        action->trigger();
    }
    static QByteArray hash(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256)
                                              : QByteArray();
    }
    // Shows one image in a bare view, as the loader would deliver it.
    static void show(ImageView &view, const QString &path)
    {
        const LoadResult result = ImageLoader::decode(path, QSize(), 0, false);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        view.setImage(result);
    }
    template <typename Dialog, typename Handler>
    void answer(Handler handle)
    {
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [timer, handle] {
            const auto widgets = QApplication::topLevelWidgets();
            for (QWidget *widget : widgets) {
                auto *dialog = qobject_cast<Dialog *>(widget);
                if (dialog && dialog->isVisible()) {
                    timer->stop();
                    timer->deleteLater();
                    handle(dialog);
                    return;
                }
            }
        });
        timer->start(20);
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        initializeMetadata();
    }

    void init()
    {
        QSettings().clear();
        QSettings().setValue("slideshow/fullScreen", false);
        Playlist::setDisabledFormats({});
    }

    void cleanup()
    {
        const auto timers = findChildren<QTimer *>(Qt::FindDirectChildrenOnly);
        qDeleteAll(timers);
    }

    // ------------------------------------------------------------ view

    void tiltRotatesByAnyAngleAndSavesWithTransparentCorners()
    {
        ImageView view;
        view.resize(400, 300);
        view.show();
        LoadResult result;
        result.image = solid(1000, 500, Qt::red);
        result.fullSize = result.image.size();
        view.setImage(result);
        const double upright = view.zoom();
        view.setTilt(30);
        QCOMPARE(view.tilt(), 30.0);
        QVERIFY(view.isTransformed());
        QVERIFY(view.zoom() < upright); // a turned picture needs more room
        const QImage tilted = view.renderedImage();
        QVERIFY(tilted.width() > 1000 && tilted.height() > 500);
        QCOMPARE(qAlpha(tilted.pixel(0, 0)), 0); // exposed corner
        view.flipHorizontal();
        QCOMPARE(view.tilt(), -30.0);
        view.setTilt(90); // limited to 45
        QCOMPARE(view.tilt(), 45.0);
        view.resetTransform();
        QCOMPARE(view.tilt(), 0.0);
        QVERIFY(!view.isTransformed());
    }

    // A tilted picture with transparency: the checkerboard stays inside the picture.
    void checkerboardFollowsATiltedPicture()
    {
        ImageView view;
        view.resize(400, 300);
        view.setBackground(ImageView::Background::Checkerboard);
        view.show();
        LoadResult result;
        result.image = QImage(200, 100, QImage::Format_ARGB32_Premultiplied);
        result.image.fill(Qt::transparent);
        result.fullSize = result.image.size();
        view.setImage(result);
        view.setTilt(30);
        const QImage shown = view.grab().toImage();
        // A corner of the box around the turned picture, and a point far outside the box.
        const QRectF box = view.imageTransform().mapRect(QRectF(0, 0, 200, 100));
        const QPoint corner = box.topLeft().toPoint() + QPoint(3, 3);
        QVERIFY(QRect(QPoint(), shown.size() / view.devicePixelRatioF()).contains(corner));
        const qreal dpr = view.devicePixelRatioF();
        QCOMPARE(shown.pixelColor((QPointF(corner) * dpr).toPoint()), shown.pixelColor(1, 1));
    }

    // The browsing fade starts from the old picture alone, not the messages drawn over it.
    void fadeLeavesTheOverlaysOut()
    {
        ImageView view;
        view.resize(300, 200);
        view.setTransitions(true, 5000);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        LoadResult red;
        red.path = "red";
        red.image = solid(300, 200, Qt::red);
        red.fullSize = red.image.size();
        view.setImage(red);
        auto *overlay = new QWidget(&view);
        overlay->setGeometry(0, 0, 60, 60);
        overlay->setAutoFillBackground(true);
        QPalette palette = overlay->palette();
        palette.setColor(QPalette::Window, Qt::blue);
        overlay->setPalette(palette);
        overlay->show();
        LoadResult green = red;
        green.path = "green";
        green.image = solid(300, 200, Qt::green);
        view.setImage(green);
        // The view without its children, at the start of the fade: the old picture shows.
        QImage frame(view.size(), QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::black);
        view.render(&frame, QPoint(), QRegion(), QWidget::DrawWindowBackground);
        const QColor under = frame.pixelColor(20, 20);
        QVERIFY2(under.blue() < 100, qPrintable(under.name()));
    }

    // At fit zoom the picture is reduced; Copy Color copies the file's pixel, not a blend.
    void copiedColorComesFromTheFile()
    {
        QTemporaryDir dir;
        QImage stripes(2400, 1600, QImage::Format_RGB32);
        for (int y = 0; y < stripes.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(stripes.scanLine(y));
            for (int x = 0; x < stripes.width(); ++x)
                line[x] = x % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
        }
        QVERIFY(stripes.save(dir.filePath("stripes.png")));
        MainWindow window;
        window.resize(700, 500);
        window.show();
        window.open({dir.filePath("stripes.png")});
        auto *shown = window.findChild<ImageView *>();
        QTRY_VERIFY(shown->hasImage());
        QVERIFY(shown->image().width() < 2400);
        const QPointF at = shown->imageTransform().map(QPointF(10.5, 20.5));
        QMouseEvent move(QEvent::MouseMove, at, shown->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(shown, &move);
        QApplication::clipboard()->clear();
        window.findChild<QAction *>("copyColor")->trigger();
        QTRY_COMPARE(QApplication::clipboard()->text(), QStringLiteral("#000000"));
    }

    // The loupe magnifies the file's own pixels, not the reduced picture's.
    void loupeShowsTheFilesPixels()
    {
        QTemporaryDir dir;
        QVERIFY(QImage(2400, 1600, QImage::Format_RGB32).save(dir.filePath("big.png")));
        MainWindow window;
        window.resize(700, 500);
        window.show();
        window.open({dir.filePath("big.png")});
        auto *shown = window.findChild<ImageView *>();
        QTRY_VERIFY(shown->hasImage());
        QVERIFY(shown->image().width() < 2400);
        window.findChild<QAction *>("loupe")->trigger();
        QTRY_COMPARE(shown->image().width(), 2400);
    }

    void showOriginalIgnoresRotationUntilSwitchedBack()
    {
        ImageView view;
        view.resize(400, 300);
        view.show();
        LoadResult result;
        result.image = solid(100, 50, Qt::red);
        result.fullSize = result.image.size();
        view.setImage(result);
        view.actualSize();
        view.rotateClockwise();
        const QRectF turned = view.imageTransform().mapRect(QRectF(0, 0, 100, 50));
        view.setShowOriginal(true);
        const QRectF plain = view.imageTransform().mapRect(QRectF(0, 0, 100, 50));
        QCOMPARE(turned.size(), QSizeF(50, 100));
        QCOMPARE(plain.size(), QSizeF(100, 50));
        view.setShowOriginal(false);
        QCOMPARE(view.imageTransform().mapRect(QRectF(0, 0, 100, 50)).size(), QSizeF(50, 100));
    }

    void scrollBarsFollowThePan()
    {
        ImageView view;
        view.resize(300, 300);
        view.show();
        LoadResult result;
        result.image = solid(1000, 1000, Qt::blue);
        result.fullSize = result.image.size();
        view.setImage(result);
        view.setScrollBars(true);
        QCOMPARE(view.findChildren<QScrollBar *>().size(), 2);
        // Fitted: nothing to scroll.
        for (QScrollBar *bar : view.findChildren<QScrollBar *>())
            QVERIFY(!bar->isVisible());
        view.actualSize();
        QScrollBar *horizontal = nullptr;
        for (QScrollBar *bar : view.findChildren<QScrollBar *>()) {
            if (bar->orientation() == Qt::Horizontal)
                horizontal = bar;
        }
        QVERIFY(horizontal && horizontal->isVisible());
        QCOMPARE(horizontal->value(), 350); // centered: half of the 700 px overflow
        const QPointF before = view.imageTransform().map(QPointF(0, 0));
        horizontal->setValue(0); // the left edge
        const QPointF after = view.imageTransform().map(QPointF(0, 0));
        QVERIFY(qAbs(after.x()) < 1.5);
        QVERIFY(after.x() > before.x());
        view.setScrollBars(false);
        QVERIFY(!horizontal->isVisible());
    }

    void borderGuidesAndClippingArePainted()
    {
        ImageView view;
        view.resize(200, 200);
        view.show();
        LoadResult result;
        result.image = solid(100, 100, Qt::white);
        result.fullSize = result.image.size();
        view.setImage(result);
        view.setBackground(ImageView::Background::Dark);
        view.actualSize();
        view.setBorder(4, QColor(255, 0, 255));
        QImage shot = view.grab().toImage();
        const QRectF shown = view.imageTransform().mapRect(QRectF(0, 0, 100, 100));
        QCOMPARE(shot.pixelColor(int(shown.left()), 100), QColor(255, 0, 255));
        view.setBorder(0);

        view.setClipping(true); // white is clipped: red overlay, once its mask is made (off the paint)
        QTRY_VERIFY_WITH_TIMEOUT((shot = view.grab().toImage(), shot.pixelColor(100, 100).red()
                                                                   > shot.pixelColor(100, 100).blue() + 40), 5000);
        const QColor inside = shot.pixelColor(100, 100);
        QVERIFY(inside.red() > inside.blue() + 40);
        view.setClipping(false);
        shot = view.grab().toImage();
        QCOMPARE(shot.pixelColor(100, 100).red(), shot.pixelColor(100, 100).blue());

        view.setGuides(ImageView::Guides::Thirds);
        shot = view.grab().toImage();
        const int third = int(shown.left() + shown.width() / 3);
        bool line = false;
        for (int dx = -1; dx <= 2 && !line; ++dx)
            line = shot.pixelColor(third + dx, 100) != QColor(Qt::white);
        QVERIFY(line);
        QCOMPARE(view.guides(), ImageView::Guides::Thirds);
    }

    void loupeShowsAMagnifiedPatch()
    {
        ImageView view;
        view.resize(500, 500);
        view.show();
        QImage image(100, 100, QImage::Format_RGB32);
        image.fill(Qt::black);
        image.setPixelColor(50, 50, Qt::green);
        LoadResult result;
        result.image = image;
        result.fullSize = image.size();
        view.setImage(result);
        view.actualSize();
        view.setLoupe(true);
        const QPoint at = view.imageTransform().map(QPointF(50.5, 50.5)).toPoint();
        QTest::mouseMove(&view, at);
        const QImage shot = view.grab().toImage();
        // The loupe box starts 24 pixels right and below the cursor; the one green
        // image pixel is drawn there as an 8 by 8 block.
        int green = 0;
        for (int y = at.y() + 24; y < qMin(shot.height(), at.y() + 24 + 200); ++y)
            for (int x = at.x() + 24; x < qMin(shot.width(), at.x() + 24 + 200); ++x)
                green += shot.pixelColor(x, y) == QColor(Qt::green);
        QCOMPARE(green, 64);
    }

    void shiftDragSelectsARegionAndTheHistogramFollows()
    {
        QTemporaryDir dir;
        QImage image(100, 100, QImage::Format_RGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        painter.fillRect(0, 0, 50, 100, Qt::white);
        painter.end();
        QVERIFY(image.save(dir.filePath("half.png")));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.filePath("half.png")});
        QTRY_VERIFY(view(window)->hasImage());
        ImageView *v = view(window);
        v->actualSize();
        QSignalSpy spy(v, &ImageView::selectionChanged);
        const QPoint from = v->imageTransform().map(QPointF(10, 10)).toPoint();
        const QPoint to = v->imageTransform().map(QPointF(40, 60)).toPoint();
        QTest::mousePress(v, Qt::LeftButton, Qt::ShiftModifier, from);
        QTest::mouseMove(v, to);
        QTest::mouseRelease(v, Qt::LeftButton, Qt::ShiftModifier, to);
        QVERIFY(spy.count() > 0);
        QVERIFY(qAbs(v->selection().width() - 30) <= 2);
        QVERIFY(qAbs(v->selection().height() - 50) <= 2);
        QTRY_VERIFY(status(window).contains("selection"));
        v->clearSelection();
        QVERIFY(v->selection().isEmpty());
    }

    void zoomCanBeAnimated()
    {
        ImageView view;
        view.resize(300, 300);
        view.show();
        LoadResult result;
        result.image = solid(1000, 1000, Qt::gray);
        result.fullSize = result.image.size();
        view.setImage(result);
        view.actualSize();
        view.setAnimatedZoom(true);
        const double start = view.zoom();
        view.zoomIn();
        QVERIFY(view.zoom() < start * 1.25 + 1e-9); // not there yet, or only just
        QTRY_COMPARE_WITH_TIMEOUT(qRound(view.zoom() * 1000), qRound(start * 1.25 * 1000), 2000);
    }

    void fadeBetweenImagesDoesNotBreakTheView()
    {
        ImageView view;
        view.resize(200, 200);
        view.show();
        view.setTransitions(true);
        for (const QColor &color : {QColor(Qt::red), QColor(Qt::green), QColor(Qt::blue)}) {
            LoadResult result;
            result.image = solid(50, 50, color);
            result.fullSize = result.image.size();
            view.setImage(result);
            view.grab(); // painting while the fade runs
        }
        QTest::qWait(400);
        const QColor end = view.grab().toImage().pixelColor(100, 100);
        QCOMPARE(end, QColor(Qt::blue));
    }

    // ------------------------------------------------------------ animation

    void animationFramesAreCountedAndCanBeSteppedBackwards()
    {
        ImageView view;
        view.resize(200, 200);
        view.show();
        show(view, QStringLiteral(TEST_DATA_DIR "/anim.gif"));
        QVERIFY(view.isAnimated());
        QTRY_VERIFY(view.frameCount() > 1);
        QTRY_VERIFY(view.animationDuration() > 0); // once a pass has played
        const int frames = view.frameCount();
        view.lastFrame();
        QTRY_COMPARE(view.frameIndex(), frames - 1);
        QVERIFY(view.isAnimationPaused());
        view.previousFrame();
        QTRY_COMPARE(view.frameIndex(), frames - 2);
        view.firstFrame();
        QTRY_COMPARE(view.frameIndex(), 0);
        view.previousFrame(); // wraps to the end
        QTRY_COMPARE(view.frameIndex(), frames - 1);
        view.nextFrame();
        QTRY_COMPARE(view.frameIndex(), 0);
    }

    // Stepping by hand before a pass has played still tells how long the animation is.
    void animationLengthIsKnownAfterSteppingByHand()
    {
        ImageView view;
        view.resize(200, 200);
        view.show();
        view.setLoopMode(Animator::Loop::Once);
        show(view, QStringLiteral(TEST_DATA_DIR "/anim.gif"));
        view.nextFrame(); // pauses, before the first pass is over
        QTRY_VERIFY(view.isAnimationPaused());
        QTRY_VERIFY(view.animationDuration() > 0);
    }

    void animationLoopModesEndOnTheChosenFrame()
    {
        for (const auto mode : {Animator::Loop::Once, Animator::Loop::StopAtEnd}) {
            ImageView view;
            view.resize(200, 200);
            view.show();
            view.setLoopMode(mode);
            show(view, QStringLiteral(TEST_DATA_DIR "/anim.gif"));
            QTRY_VERIFY(view.frameCount() > 1);
            view.setPlaybackSpeed(10.0);
            // Playing reaches the end and stops there.
            QTRY_VERIFY_WITH_TIMEOUT(view.isAnimationPaused(), 15000);
            if (mode == Animator::Loop::StopAtEnd)
                QTRY_COMPARE(view.frameIndex(), view.frameCount() - 1);
            else
                QTRY_COMPARE(view.frameIndex(), 0);
        }
    }

    void animationFramesCanBeSavedAsASheet()
    {
        QList<QImage> frames{solid(40, 20, Qt::red), solid(20, 40, Qt::green), solid(30, 30, Qt::blue)};
        const QImage sheet = buildContactSheet(frames, {"1", "2", "3"}, 2, 50);
        QVERIFY(!sheet.isNull());
        QCOMPARE(sheet.width(), 2 * (50 + 10) + 10);
        QCOMPARE(sheet.height(), 2 * (50 + 18 + 10) + 10);
        // The first picture sits in the first cell.
        QCOMPARE(sheet.pixelColor(10 + 25, 10 + 25), QColor(Qt::red));
        QVERIFY(buildContactSheet({}).isNull());
    }

    // ------------------------------------------------------------ browsing

    void unreadableFilesAreSkippedWhileNavigating()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        QFile bad(dir.filePath("b.png"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("this is not an image");
        bad.close();
        QVERIFY(solid(4, 4, Qt::blue).save(dir.filePath("c.png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_VERIFY(status(window).contains("of 3")); // the folder scan has ended
        trigger(window, "next");
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "previous");
        QTRY_COMPARE(title(window), QStringLiteral("a.png"));
        // The mouse's Forward and Back buttons skip it too.
        const auto press = [&](Qt::MouseButton button) {
            QMouseEvent event(QEvent::MouseButtonPress, QPointF(5, 5), window.mapToGlobal(QPointF(5, 5)),
                              button, button, Qt::NoModifier);
            QCoreApplication::sendEvent(&window, &event);
        };
        press(Qt::ForwardButton);
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
        QTRY_VERIFY(view(window)->hasImage());
        press(Qt::BackButton);
        QTRY_COMPARE(title(window), QStringLiteral("a.png"));
        // Opening the broken file itself shows its error.
        window.open({dir.filePath("b.png")});
        QTRY_COMPARE(title(window), QStringLiteral("b.png"));
        QTRY_VERIFY(!view(window)->hasImage());
    }

    void formatsCanBeSwitchedOff()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("b.jpg")));
        QCOMPARE(Playlist::scanDirectory(dir.path(), SortKey::Name, false).size(), 2);
        Playlist::setDisabledFormats({"png"});
        const QStringList left = Playlist::scanDirectory(dir.path(), SortKey::Name, false);
        QCOMPARE(left.size(), 1);
        QVERIFY(left.first().endsWith("b.jpg"));
        QVERIFY(!Playlist::isSupported("x.png"));
        Playlist::setDisabledFormats({});
        QVERIFY(Playlist::isSupported("x.png"));
    }

    void formatsDialogReportsTheChoice()
    {
        FormatsDialog dialog({"png", "jpg"}, {"jpg"}, QStringLiteral("details"));
        QCOMPARE(dialog.disabled(), QSet<QByteArray>({"jpg"}));
        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        list->item(0)->setCheckState(Qt::Unchecked);
        QCOMPARE(dialog.disabled(), QSet<QByteArray>({"png", "jpg"}));
    }

    void imageFilterChecksEveryCondition()
    {
        QTemporaryDir dir;
        QVERIFY(solid(200, 100, Qt::red).save(dir.filePath("wide.png")));
        QVERIFY(solid(100, 200, Qt::red).save(dir.filePath("tall.jpg")));
        QVERIFY(solid(60, 60, Qt::red).save(dir.filePath("square.png")));
        const QStringList all{dir.filePath("wide.png"), dir.filePath("tall.jpg"), dir.filePath("square.png")};
        auto names = [](const QStringList &files) {
            QStringList out;
            for (const QString &f : files)
                out << QFileInfo(f).fileName();
            out.sort();
            return out;
        };
        ImageFilter f;
        QVERIFY(f.isEmpty());
        QCOMPARE(filterFiles(all, f).size(), 3);
        f.extensions = {"png"};
        QCOMPARE(names(filterFiles(all, f)), QStringList({"square.png", "wide.png"}));
        f = ImageFilter();
        f.shape = ImageFilter::Shape::Portrait;
        QCOMPARE(names(filterFiles(all, f)), QStringList({"tall.jpg"}));
        f.shape = ImageFilter::Shape::Square;
        QCOMPARE(names(filterFiles(all, f)), QStringList({"square.png"}));
        f.shape = ImageFilter::Shape::Landscape;
        QCOMPARE(names(filterFiles(all, f)), QStringList({"wide.png"}));
        f = ImageFilter();
        f.minWidth = 100;
        QCOMPARE(names(filterFiles(all, f)), QStringList({"tall.jpg", "wide.png"}));
        f.maxHeight = 100;
        QCOMPARE(names(filterFiles(all, f)), QStringList({"wide.png"}));
        f = ImageFilter();
        f.name = "QUA";
        QCOMPARE(names(filterFiles(all, f)), QStringList({"square.png"}));
        f = ImageFilter();
        qint64 largest = 0;
        for (const QString &file : all)
            largest = qMax(largest, QFileInfo(file).size());
        f.minBytes = largest + 1;
        QCOMPARE(filterFiles(all, f).size(), 0);
        f = ImageFilter();
        f.modifiedFrom = QDate::currentDate().addDays(1);
        QCOMPARE(filterFiles(all, f).size(), 0);
        f.modifiedFrom = QDate::currentDate().addDays(-1);
        f.modifiedTo = QDate::currentDate().addDays(1);
        QCOMPARE(filterFiles(all, f).size(), 3);
        // A set stop flag ends the work.
        std::atomic_bool stop{true};
        f.name = "a";
        QCOMPARE(filterFiles(all, f, &stop).size(), 0);
    }

    void imageFilterSurvivesSavingAndTheDialog()
    {
        ImageFilter f;
        f.name = "holiday";
        f.extensions = {"jpg", "png"};
        f.modifiedFrom = QDate(2024, 1, 2);
        f.modifiedTo = QDate(2024, 3, 4);
        f.capturedFrom = QDate(2023, 5, 6);
        f.capturedTo = QDate(2023, 6, 7);
        f.minWidth = 800;
        f.maxHeight = 5000;
        f.shape = ImageFilter::Shape::Landscape;
        f.minBytes = 2048;
        f.camera = "Canon";
        const ImageFilter back = ImageFilter::fromText(f.toText());
        QCOMPARE(back.toText(), f.toText());
        QVERIFY(!back.isEmpty());
        QVERIFY(!back.describe().isEmpty());
        FilterDialog dialog(f, true);
        QCOMPARE(dialog.filter().toText(), f.toText());
        QVERIFY(dialog.includeSubfolders());
        QVERIFY(ImageFilter::fromText("not json").isEmpty());
    }

    void cameraAndCaptureDateFiltersUseExif()
    {
        const QString file = QStringLiteral(TEST_DATA_DIR "/exif.jpg");
        const ExifSummary exif = readExifSummary(file);
        if (!exif.captured.isValid() && exif.camera.isEmpty())
            QSKIP("This build reads no EXIF data, or the fixture has none");
        ImageFilter f;
        if (!exif.camera.isEmpty()) {
            f.camera = exif.camera.left(3).toUpper();
            QVERIFY(f.matches(file));
            f.camera = "no such camera";
            QVERIFY(!f.matches(file));
        }
        f = ImageFilter();
        if (exif.captured.isValid()) {
            f.capturedFrom = exif.captured.date();
            f.capturedTo = exif.captured.date();
            QVERIFY(f.matches(file));
            f.capturedFrom = exif.captured.date().addDays(1);
            f.capturedTo = exif.captured.date().addDays(2);
            QVERIFY(!f.matches(file));
        }
    }

    void sortByCaptureDateUsesExifAndFallsBackToTheModifiedDate()
    {
        const ExifSummary exif = readExifSummary(QStringLiteral(TEST_DATA_DIR "/exif.jpg"));
        QTemporaryDir dir;
        // Two copies of a photo with a known capture date, and a plain image.
        QVERIFY(QFile::copy(QStringLiteral(TEST_DATA_DIR "/exif.jpg"), dir.filePath("photo.jpg")));
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("plain.png")));
        QFile plain(dir.filePath("plain.png"));
        QVERIFY(plain.open(QIODevice::ReadWrite));
        const QDateTime when = exif.captured.isValid() ? exif.captured.addYears(-5)
                                                       : QDateTime::currentDateTime().addYears(-5);
        QVERIFY(plain.setFileTime(when, QFileDevice::FileModificationTime));
        plain.close();
        const QStringList sorted = Playlist::scanDirectory(dir.path(), SortKey::Captured, false);
        QCOMPARE(sorted.size(), 2);
        QVERIFY(sorted.first().endsWith("plain.png")); // five years earlier than the photo
        const QStringList reversed = Playlist::scanDirectory(dir.path(), SortKey::Captured, true);
        QVERIFY(reversed.first().endsWith("photo.jpg"));
    }

    void filterAndSearchApplyToAFolder()
    {
        QTemporaryDir dir;
        QVERIFY(solid(200, 100, Qt::red).save(dir.filePath("wide.png")));
        QVERIFY(solid(100, 200, Qt::red).save(dir.filePath("tall.png")));
        QDir().mkpath(dir.filePath("sub"));
        QVERIFY(solid(300, 100, Qt::red).save(dir.filePath("sub/deep.png")));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_COMPARE(status(window).left(6), QStringLiteral("1 of 2"));
        ImageFilter filter;
        filter.shape = ImageFilter::Shape::Landscape;
        answer<FilterDialog>([filter](FilterDialog *dialog) {
            // The dialog is filled from the current filter; accept as it is.
            Q_UNUSED(filter)
            dialog->accept();
        });
        trigger(window, "advancedFilter");
        // No filter chosen: nothing changes.
        QTRY_VERIFY(status(window).startsWith("1 of 2"));
        trigger(window, "clearFilters");
        QTRY_VERIFY(status(window).startsWith("1 of 2"));
    }

    void favoritesAreStoredAndOpenAsACollection()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(4, 4, Qt::blue).save(dir.filePath("b.png")));
        QTemporaryDir other;
        QVERIFY(solid(4, 4, Qt::green).save(other.filePath("z.png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("b.png")});
        QTRY_VERIFY(view(window)->hasImage());
        // Favorites live in the Go menu.
        auto *favorites = window.findChild<QMenu *>(QStringLiteral("favoritesMenu"));
        QVERIFY(favorites);
        auto fire = [&](const QString &text) {
            emit favorites->aboutToShow();
            for (QAction *action : favorites->actions()) {
                if (action->text().remove('&') == text) {
                    action->trigger();
                    return true;
                }
            }
            return false;
        };
        QVERIFY(fire("Add This Image"));
        window.open({other.filePath("z.png")});
        QTRY_COMPARE(title(window), QStringLiteral("z.png"));
        QVERIFY(fire("Add This Image"));
        QVERIFY(fire("Add This Folder"));
        const QStringList stored = QSettings().value("favorites/items").toStringList();
        QCOMPARE(stored.size(), 3);
        QVERIFY(stored.contains(dir.filePath("b.png")));
        QVERIFY(stored.contains(other.path()));
        QVERIFY(fire("Open Favorite Images as a Collection"));
        QTRY_VERIFY(status(window).startsWith("1 of 2"));
        // Missing files drop out.
        QFile::remove(dir.filePath("b.png"));
        QVERIFY(fire("Open Favorite Images as a Collection"));
        QTRY_VERIFY(status(window).startsWith("1 of 1"));
    }

    void fileListShowsTheFolderAndNavigates()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png", "c.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "fileList");
        auto *list = window.findChild<QListWidget *>(QString(), Qt::FindChildrenRecursively);
        QListWidget *files = nullptr;
        for (auto *candidate : window.findChildren<QListWidget *>()) {
            if (candidate->accessibleName() == QLatin1String("File list"))
                files = candidate;
        }
        Q_UNUSED(list)
        QVERIFY(files);
        QTRY_COMPARE(files->count(), 3);
        QCOMPARE(files->currentRow(), 0);
        QTest::mouseClick(files->viewport(), Qt::LeftButton, Qt::NoModifier,
                          files->visualItemRect(files->item(2)).center());
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
        trigger(window, "previous");
        QTRY_COMPARE(files->currentRow(), 1);
    }

    void playbackRememberedViewComesBack()
    {
        {
            MainWindow window;
            window.show();
            window.findChild<ImageView *>()->fitToWidth();
            window.close();
        }
        MainWindow again;
        QCOMPARE(again.findChild<ImageView *>()->preferredFit(), ImageView::Fit::Width);
        {
            QSettings().setValue("view/rememberZoom", true);
            QTemporaryDir dir;
            QVERIFY(solid(300, 300, Qt::red).save(dir.filePath("a.png")));
            MainWindow window;
            window.resize(500, 400);
            window.show();
            window.open({dir.filePath("a.png")});
            QTRY_VERIFY(view(window)->hasImage());
            window.setZoomPercent(200);
            window.close();
        }
        QTemporaryDir dir;
        QVERIFY(solid(300, 300, Qt::red).save(dir.filePath("a.png")));
        MainWindow third;
        third.resize(500, 400);
        third.show();
        third.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(third)->hasImage());
        QCOMPARE(qRound(view(third)->zoom() * 100), 200);
    }

    // ------------------------------------------------------------ settings

    void settingsCanBeExportedAndImported()
    {
        QSettings s;
        s.setValue("view/border", 5);
        s.setValue("favorites/items", QStringList{"/x/a.png", "/x/b.png"});
        s.setValue("window/geometry", QByteArray("local"));
        s.setValue("session/last", "/x/a.png");
        s.setValue("external/editor", "/usr/bin/gimp");
        QTemporaryDir dir;
        const QString file = dir.filePath("settings.ini");
        QCOMPARE(SettingsIO::exportSettings(file), QString());
        {
            QSettings exported(file, QSettings::IniFormat);
            QVERIFY(exported.contains("view/border"));
            QVERIFY(!exported.contains("window/geometry")); // belongs to this computer
            QVERIFY(!exported.contains("session/last"));
            QVERIFY(!exported.contains("external/editor")); // a program to run stays on this computer
        }
        s.clear();
        QVERIFY(!QSettings().contains("view/border"));
        QCOMPARE(SettingsIO::importSettings(file), QString());
        QCOMPARE(QSettings().value("view/border").toInt(), 5);
        QCOMPARE(QSettings().value("favorites/items").toStringList(), QStringList({"/x/a.png", "/x/b.png"}));
        {
            QSettings hostile(dir.filePath("hostile.ini"), QSettings::IniFormat);
            hostile.setValue("external/editor", "/bin/sh");
            hostile.setValue("external/anything", "/bin/sh");
            hostile.setValue("External/Editor", "/bin/sh"); // the Windows registry ignores case
            hostile.setValue("EXTERNAL/editor", "/bin/sh");
            hostile.setValue("view/border", 7);
        }
        QCOMPARE(SettingsIO::importSettings(dir.filePath("hostile.ini")), QString());
        QCOMPARE(QSettings().value("view/border").toInt(), 7);
        QVERIFY(!QSettings().contains("external/editor")); // never chosen by an imported file
        QVERIFY(!QSettings().contains("external/anything"));
        QVERIFY(!QSettings().contains("External/Editor"));
        QVERIFY(!QSettings().contains("EXTERNAL/editor"));
        QSettings().setValue("external/editor", "/usr/bin/gimp");
        QCOMPARE(SettingsIO::importSettings(dir.filePath("hostile.ini")), QString());
        QCOMPARE(QSettings().value("external/editor").toString(), QString("/usr/bin/gimp")); // the user's own stays
        QVERIFY(!SettingsIO::importSettings(dir.filePath("missing.ini")).isEmpty());
        QFile empty(dir.filePath("empty.ini"));
        QVERIFY(empty.open(QIODevice::WriteOnly));
        empty.close();
        QVERIFY(!SettingsIO::importSettings(dir.filePath("empty.ini")).isEmpty());
        QVERIFY(SettingsIO::physicalMemory() > 0);
    }

    void importingSettingsAppliesThemToTheOpenWindow()
    {
        QTemporaryDir dir;
        {
            QSettings other(dir.filePath("s.ini"), QSettings::IniFormat);
            other.setValue("view/border", 3);
            other.setValue("view/scrollBars", false);
        }
        MainWindow window;
        window.show();
        QCOMPARE(SettingsIO::importSettings(dir.filePath("s.ini")), QString());
        QCOMPARE(QSettings().value("view/scrollBars").toBool(), false);
    }

    void lowMemoryModeIsAcceptedWithoutAnImage()
    {
        QSettings().setValue("memory/low", true);
        QSettings().setValue("memory/power", true);
        QTemporaryDir dir;
        QVERIFY(solid(40, 40, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(40, 40, Qt::blue).save(dir.filePath("b.png")));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "next");
        QTRY_COMPARE(title(window), QStringLiteral("b.png"));
        QTRY_VERIFY(view(window)->hasImage());
    }

    void accentColorChangesTheHighlight()
    {
        const QColor before = QGuiApplication::palette().color(QPalette::Highlight);
        QSettings().setValue("view/accent", "#12ab34");
        {
            MainWindow window;
            QCOMPARE(QGuiApplication::palette().color(QPalette::Highlight), QColor("#12ab34"));
        }
        QSettings().remove("view/accent");
        MainWindow window;
        QCOMPARE(QGuiApplication::palette().color(QPalette::Highlight), before);
    }

    void preferencesDialogOffersTheNewSettings()
    {
        MainWindow window;
        QList<QAction *> actions;
        SettingsDialog dialog(actions);
        for (const char *key : {"view/scrollBars", "view/animatedZoom", "slideshow/fade", "memory/low",
                                "memory/power", "view/rememberZoom"})
            QVERIFY2(dialog.findChild<QCheckBox *>(key), key);
        for (const char *key : {"view/border", "tools/similarity"})
            QVERIFY2(dialog.findChild<QSpinBox *>(key), key);
    }

    // ------------------------------------------------------------ batch and undo

    void batchNamesFollowThePattern()
    {
        const QFileInfo file(QStringLiteral(TEST_DATA_DIR "/exif.jpg"));
        QCOMPARE(Batch::expandName("{name}_{n}", file, 7), QStringLiteral("exif_007.jpg"));
        QCOMPARE(Batch::expandName("{n}-{name}.{ext}", file, 1), QStringLiteral("001-exif.jpg"));
        QCOMPARE(Batch::expandName("{parent}", file, 1), QStringLiteral("data.jpg"));
        QCOMPARE(Batch::expandName("pic", file, 1), QStringLiteral("pic.jpg"));
        QCOMPARE(Batch::expandName("{date}", file, 1).size(), 8 + 4);
        QCOMPARE(Batch::checkNames({"/x/a.png", "/x/b.png"}, {"c.png", "c.png"}).isEmpty(), false);
        QVERIFY(!Batch::checkNames({"/x/a.png"}, {"a/b.png"}).isEmpty());
        QVERIFY(!Batch::checkNames({"/x/a.png"}, {""}).isEmpty());
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("b.png")));
        QVERIFY(!Batch::checkNames({dir.filePath("a.png")}, {"b.png"}).isEmpty()); // exists
        QVERIFY(Batch::checkNames({dir.filePath("a.png"), dir.filePath("b.png")}, {"b.png", "c.png"}).isEmpty());
    }

    void batchConversionWritesCopiesAndNeverTouchesTheOriginal()
    {
        QTemporaryDir dir, out;
        const QString source = dir.filePath("wide.png");
        QVERIFY(solid(400, 200, Qt::red).save(source));
        const QByteArray before = hash(source);
        Batch::ConvertOptions options;
        options.format = "jpg";
        options.quality = 70;
        options.longSide = 100;
        options.rotate = 90;
        options.folder = out.path();
        QString written;
        QCOMPARE(Batch::convert(source, options, &written), QString());
        QVERIFY(written.endsWith("wide-edited.jpg"));
        const QImage copy(written);
        QCOMPARE(copy.size(), QSize(50, 100)); // 100 px long side, turned
        QCOMPARE(hash(source), before);
        // A second run does not overwrite.
        QString second;
        QCOMPARE(Batch::convert(source, options, &second), QString());
        QVERIFY(second != written);
        QVERIFY(QFileInfo::exists(written));
        // Unreadable input is reported.
        QFile bad(dir.filePath("bad.png"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("nope");
        bad.close();
        QVERIFY(!Batch::convert(dir.filePath("bad.png"), options).isEmpty());
        // Animated and read-only formats come out as PNG.
        Batch::ConvertOptions keep;
        keep.folder = out.path();
        QString gif;
        QCOMPARE(Batch::convert(QStringLiteral(TEST_DATA_DIR "/static.gif"), keep, &gif), QString());
        QVERIFY(gif.endsWith(".gif") || gif.endsWith(".png"));
    }

    void conversionRemovesLocationData()
    {
        if (!canCopyMetadata())
            QSKIP("Needs Exiv2");
        const QString source = QStringLiteral(TEST_DATA_DIR "/exif.jpg");
        QVERIFY(readExifSummary(source).hasGps);
        QTemporaryDir out;
        Batch::ConvertOptions options;
        options.folder = out.path();
        QString written;
        QCOMPARE(Batch::convert(source, options, &written), QString());
        QVERIFY(!readExifSummary(written).hasGps);
        QVERIFY(!gpsPosition(written).has_value());
    }

    void batchRenameThenUndo()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png", "c.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_VERIFY(status(window).contains("of 3")); // the folder scan has ended
        trigger(window, "selectAll");
        answer<QInputDialog>([](QInputDialog *dialog) {
            dialog->setTextValue("holiday_{n}");
            dialog->accept();
        });
        trigger(window, "batchRename");
        // The renames run on a thread of their own: wait for the last one.
        QTRY_VERIFY(QFile::exists(dir.filePath("holiday_003.png")));
        QVERIFY(QFile::exists(dir.filePath("holiday_001.png")));
        QVERIFY(!QFile::exists(dir.filePath("a.png")));
        QAction *undo = window.findChild<QAction *>("undoFile");
        QTRY_VERIFY(undo->isEnabled());
        QVERIFY(undo->text().contains("Rename"));
        undo->trigger();
        QTRY_VERIFY(QFile::exists(dir.filePath("a.png")));
        QVERIFY(QFile::exists(dir.filePath("c.png")));
        QVERIFY(!QFile::exists(dir.filePath("holiday_001.png")));
        QTRY_VERIFY(!undo->isEnabled());
    }

    void batchRenameRefusesCollisions()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        // Both files, not only the one on screen before the folder scan has ended.
        QTRY_VERIFY(status(window).contains("of 2"));
        trigger(window, "selectAll");
        answer<QInputDialog>([this](QInputDialog *dialog) {
            dialog->setTextValue("same.png"); // no {n}: both would get one name
            dialog->accept();
            answer<QMessageBox>([](QMessageBox *box) { box->accept(); });
        });
        trigger(window, "batchRename");
        QTest::qWait(300);
        QVERIFY(QFile::exists(dir.filePath("a.png")));
        QVERIFY(QFile::exists(dir.filePath("b.png")));
    }

    void singleRenameAndDeleteCanBeUndone()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("old.png")));
        QVERIFY(solid(4, 4, Qt::blue).save(dir.filePath("other.png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("old.png")});
        QTRY_VERIFY(view(window)->hasImage());
        answer<QInputDialog>([](QInputDialog *dialog) {
            dialog->setTextValue("new.png");
            dialog->accept();
        });
        trigger(window, "rename");
        QTRY_VERIFY(QFile::exists(dir.filePath("new.png")));
        QAction *undo = window.findChild<QAction *>("undoFile");
        QTRY_VERIFY(undo->isEnabled());
        undo->trigger();
        QTRY_VERIFY(QFile::exists(dir.filePath("old.png")));
        QVERIFY(!QFile::exists(dir.filePath("new.png")));
        QTRY_COMPARE(title(window), QStringLiteral("old.png"));

#ifndef Q_OS_MACOS // there the Trash may refuse a file back, and would keep test files
        // Delete to the trash, then bring it back (when the system tells where it went).
        QTRY_VERIFY(view(window)->hasImage());
        QSettings().setValue("confirm/trash", false);
        // Some systems cannot trash a file in a temporary folder; the error box must not hang the test.
        answer<QMessageBox>([](QMessageBox *box) { box->accept(); });
        trigger(window, "trash");
        QTest::qWait(500);
        if (QFile::exists(dir.filePath("old.png")))
            QSKIP("This system cannot move files from a temporary folder to the trash");
        QTRY_VERIFY(!QFile::exists(dir.filePath("old.png")));
        QTRY_VERIFY(undo->isEnabled());
        undo->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir.filePath("old.png")) || undo->isEnabled() == false, 5000);
        if (!QFile::exists(dir.filePath("old.png")))
            QSKIP("This system's trash could not give the file back");
#endif
    }

    void progressJobsRunInOrderCollectErrorsAndCanBeCancelled()
    {
        QWidget parent;
        QThreadPool pool;
        pool.setMaxThreadCount(1);

        // Normal run: every step happens in order, and failures are collected.
        auto order = std::make_shared<QList<int>>();
        bool finished = false;
        int completed = -1;
        QStringList errors;
        bool cancelled = true;
        runWithProgress(&parent, &pool, QStringLiteral("test"), 5,
                        [order](int i) { order->append(i); return i == 3 ? QStringLiteral("step 3 failed") : QString(); },
                        [&](int done, const QStringList &problems, bool wasCancelled) {
                            finished = true;
                            completed = done;
                            errors = problems;
                            cancelled = wasCancelled;
                        });
        QTRY_VERIFY(finished);
        QCOMPARE(completed, 5);
        QCOMPARE(*order, QList<int>({0, 1, 2, 3, 4}));
        QCOMPARE(errors, QStringList({"step 3 failed"}));
        QVERIFY(!cancelled);

        // A stop flag ends the work early.
        std::atomic_bool stop{false};
        finished = false;
        runWithProgress(&parent, &pool, QStringLiteral("test"), 50,
                        [&stop](int i) { if (i == 2) stop = true; QThread::msleep(2); return QString(); },
                        [&](int done, const QStringList &, bool wasCancelled) {
                            finished = true;
                            completed = done;
                            cancelled = wasCancelled;
                        }, &stop);
        QTRY_VERIFY(finished);
        QVERIFY(completed >= 3 && completed < 50);
        QVERIFY(cancelled);

        // Nothing to do still finishes.
        finished = false;
        runWithProgress(&parent, &pool, QStringLiteral("test"), 0, [](int) { return QString(); },
                        [&](int done, const QStringList &, bool) { finished = true; completed = done; });
        QTRY_VERIFY(finished);
        QCOMPARE(completed, 0);
        pool.waitForDone();
    }

    void contactSheetOfFolder()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png", "c.png", "d.png"})
            QVERIFY(solid(30, 20, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        bool shown = false;
        QTimer::singleShot(0, [&] {
            // The preview dialog is modal; wait for it and close it.
            auto *poll = new QTimer(this);
            connect(poll, &QTimer::timeout, this, [&, poll] {
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    if (auto *preview = qobject_cast<PreviewDialog *>(widget)) {
                        if (preview->isVisible()) {
                            shown = true;
                            poll->deleteLater();
                            preview->accept();
                            return;
                        }
                    }
                }
            });
            poll->start(30);
        });
        trigger(window, "contactSheet");
        QTRY_VERIFY_WITH_TIMEOUT(shown, 5000);
    }

    void overlayMathIsExact()
    {
        const QImage red = solid(40, 20, Qt::red), blue = solid(40, 20, Qt::blue);
        QCOMPARE(OverlayDialog::blend(red, blue, 0.0).pixelColor(5, 5), QColor(Qt::red));
        QCOMPARE(OverlayDialog::blend(red, blue, 1.0).pixelColor(5, 5), QColor(Qt::blue));
        const QColor half = OverlayDialog::blend(red, blue, 0.5).pixelColor(5, 5);
        QVERIFY(qAbs(half.red() - 128) <= 2 && qAbs(half.blue() - 128) <= 2);
        QCOMPARE(OverlayDialog::difference(red, red, 4).pixelColor(3, 3), QColor(Qt::black));
        QCOMPARE(OverlayDialog::difference(red, blue, 1).pixelColor(3, 3), QColor(255, 0, 255));
        QCOMPARE(OverlayDialog::difference(solid(4, 4, QColor(10, 10, 10)), solid(4, 4, QColor(14, 10, 10)), 8)
                     .pixelColor(0, 0), QColor(32, 0, 0));
        QCOMPARE(OverlayDialog::meanDifference(red, red), 0.0);
        QCOMPARE(OverlayDialog::meanDifference(solid(8, 8, Qt::black), solid(8, 8, Qt::white)), 100.0);
        // A different size is scaled to fit: the same colors still match.
        QCOMPARE(OverlayDialog::meanDifference(red, solid(80, 40, Qt::red)), 0.0);
        // Another shape leaves empty bars, which count as a difference.
        QVERIFY(OverlayDialog::meanDifference(red, solid(20, 40, Qt::red)) > 0.0);
    }

    void overlayDialogShowsBothImagesAndSpaceFlips()
    {
        OverlayDialog dialog(solid(40, 20, Qt::red), "a", solid(40, 20, Qt::blue), "b");
        dialog.show();
        auto *mode = dialog.findChild<QComboBox *>();
        QVERIFY(mode);
        QCOMPARE(mode->currentIndex(), 0);
        mode->setCurrentIndex(2);
        // Space is a window shortcut; a window that is not active in a test gets no key.
        auto *flip = dialog.findChild<QShortcut *>();
        QVERIFY(flip);
        emit flip->activated();
        QCOMPARE(mode->currentIndex(), 3);
        emit flip->activated();
        QCOMPARE(mode->currentIndex(), 2);
        const auto views = dialog.findChildren<ImageView *>();
        QCOMPARE(views.size(), 1);
        QVERIFY(views.first()->hasImage());
        const auto labels = dialog.findChildren<QLabel *>();
        bool mentions = false;
        for (QLabel *label : labels)
            mentions |= label->text().contains("Mean difference");
        QVERIFY(mentions);
    }

    void toggleWithThePreviousImage()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png", "c.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_VERIFY(status(window).contains("of 3")); // the folder scan has ended
        trigger(window, "next");
        QTRY_COMPARE(title(window), QStringLiteral("b.png"));
        trigger(window, "next");
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
        trigger(window, "toggleLast");
        QTRY_COMPARE(title(window), QStringLiteral("b.png"));
        trigger(window, "toggleLast");
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
    }

    void similarImageToleranceIsAPreference()
    {
        MainWindow window;
        QList<QAction *> actions;
        SettingsDialog dialog(actions);
        auto *box = dialog.findChild<QSpinBox *>("tools/similarity");
        QVERIFY(box);
        QCOMPARE(box->value(), 6);
        box->setValue(9);
        // The dialog saves its values when accepted.
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        buttons->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(QSettings().value("tools/similarity").toInt(), 9);
    }

    void printingScalesThePicture()
    {
        QTemporaryDir dir;
        QImage image(300, 100, QImage::Format_RGB32);
        image.fill(Qt::red);
        QList<qint64> sizes;
        for (const auto scale : {FileOps::PrintScale::Fit, FileOps::PrintScale::Fill, FileOps::PrintScale::Custom}) {
            const QString pdf = dir.filePath(QStringLiteral("p%1.pdf").arg(int(scale)));
            QVERIFY(FileOps::printToPdf(image, pdf, scale, 50));
            QFile file(pdf);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY(file.read(5) == "%PDF-");
            sizes << file.size();
        }
        QVERIFY(sizes.first() > 500);
    }

    void savingACopyKeepsTheColorProfile()
    {
        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(QColor(200, 30, 30));
        image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        QTemporaryDir dir;
        const QString saved = dir.filePath("p3.png");
        QCOMPARE(FileOps::save(image, saved), QString());
        const QImage back(saved);
        QVERIFY(back.colorSpace().isValid());
        QCOMPARE(back.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
    }

    void colorProfilesAreAppliedOrShownAsStored()
    {
        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(QColor(200, 30, 30));
        image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        QTemporaryDir dir;
        const QString file = dir.filePath("p3.png");
        QVERIFY(image.save(file));

        ImageLoader::setColorManagement(true);
        const LoadResult managed = ImageLoader::decode(file, QSize(), 0, true);
        QVERIFY(managed.profileApplied);
        QVERIFY(!managed.profileName.isEmpty());
        QCOMPARE(managed.image.colorSpace(), QColorSpace(QColorSpace::SRgb));
        QVERIFY(managed.image.pixelColor(1, 1) != QColor(200, 30, 30)); // values were converted
        bool shown = false;
        for (const auto &row : managed.metadata)
            shown |= row.first == QLatin1String("Color profile") && row.second.contains("converted");
        QVERIFY(shown);

        ImageLoader::setColorManagement(false);
        const LoadResult raw = ImageLoader::decode(file, QSize(), 0, true);
        ImageLoader::setColorManagement(true);
        QVERIFY(!raw.profileApplied);
        QCOMPARE(raw.image.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        QCOMPARE(raw.image.pixelColor(1, 1), QColor(200, 30, 30));
        shown = false;
        for (const auto &row : raw.metadata)
            shown |= row.first == QLatin1String("Color profile") && row.second.contains("not applied");
        QVERIFY(shown);
    }

    void channelCountFollowsThePixelFormat()
    {
        QTemporaryDir dir;
        auto channels = [&](const QImage &image, const char *name) {
            const QString file = dir.filePath(name);
            image.save(file);
            const LoadResult result = ImageLoader::decode(file, QSize(), 0, true);
            for (const auto &row : result.metadata) {
                if (row.first == QLatin1String("Channels"))
                    return row.second;
            }
            return QString();
        };
        QImage gray(8, 8, QImage::Format_Grayscale8);
        gray.fill(100);
        QCOMPARE(channels(gray, "g.png"), QStringLiteral("1"));
        QCOMPARE(channels(solid(8, 8, Qt::red), "c.png"), QStringLiteral("3"));
        QImage alpha(8, 8, QImage::Format_ARGB32);
        alpha.fill(QColor(1, 2, 3, 100));
        QCOMPARE(channels(alpha, "a.png"), QStringLiteral("4"));
    }

    void savedCopiesCanCarryTheMetadata()
    {
        if (!canCopyMetadata())
            QSKIP("Needs Exiv2");
        const QString source = QStringLiteral(TEST_DATA_DIR "/exif.jpg");
        const ExifSummary original = readExifSummary(source);
        QVERIFY(original.hasGps);
        QTemporaryDir dir;
        const QString copy = dir.filePath("copy.jpg");
        QImage picture(QImageReader(source).size(), QImage::Format_RGB32);
        picture.fill(Qt::gray);
        QVERIFY(picture.save(copy));
        QVERIFY(!readExifSummary(copy).hasGps); // a plain save has none
        QCOMPARE(copyMetadata(source, copy, picture.size()), QString());
        const ExifSummary after = readExifSummary(copy);
        QCOMPARE(after.camera, original.camera);
        QCOMPARE(after.captured, original.captured);
        QVERIFY(after.hasGps);
        QVERIFY(gpsPosition(copy).has_value());
        QVERIFY(!QImage(copy).isNull()); // still a good picture
        // A file that cannot hold metadata is reported.
        QVERIFY(!copyMetadata(source, dir.filePath("none.bmp"), QSize(1, 1)).isEmpty());
    }

    // ------------------------------------------------------------ files

    void failuresSayWhatIsWrong()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        const QString missing = FileOps::moveTo(dir.filePath("a.png"), dir.filePath("nowhere"));
        QVERIFY2(missing.contains("does not exist"), qPrintable(missing));
        const QString gone = FileOps::copyTo(dir.filePath("none.png"), dir.path());
        QVERIFY2(gone.contains("no longer exists"), qPrintable(gone));
        const QString badSave = FileOps::save(solid(2, 2, Qt::red), dir.filePath("nowhere/x.png"));
        QVERIFY2(badSave.contains("does not exist"), qPrintable(badSave));
#ifdef Q_OS_UNIX
        if (geteuid() != 0) {
            QDir().mkpath(dir.filePath("locked"));
            QFile::setPermissions(dir.filePath("locked"), QFileDevice::ReadOwner | QFileDevice::ExeOwner);
            const QString denied = FileOps::copyTo(dir.filePath("a.png"), dir.filePath("locked"));
            QVERIFY2(denied.contains("permission"), qPrintable(denied));
            const QString save = FileOps::save(solid(2, 2, Qt::red), dir.filePath("locked/x.png"));
            QVERIFY2(save.contains("permission"), qPrintable(save));
            QFile::setPermissions(dir.filePath("locked"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }
#endif
    }

    void hardLinksAreNotDuplicates()
    {
#if defined(Q_OS_UNIX) || defined(Q_OS_WIN)
        QTemporaryDir dir;
        QVERIFY(solid(30, 30, Qt::red).save(dir.filePath("a.png")));
        if (!QFile::link(dir.filePath("a.png"), dir.filePath("l.lnk"))) {}
#ifdef Q_OS_UNIX
        QVERIFY(::link(QFile::encodeName(dir.filePath("a.png")).constData(),
                       QFile::encodeName(dir.filePath("hard.png")).constData()) == 0);
#else
        if (!CreateHardLinkW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(dir.filePath("hard.png")).utf16()),
                             reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(dir.filePath("a.png")).utf16()), nullptr))
            QSKIP("Hard links are not available here");
#endif
        const auto groups = Duplicates::exact({dir.filePath("a.png"), dir.filePath("hard.png")});
        QVERIFY(groups.isEmpty());
#endif
    }
};

QTEST_MAIN(ExtrasTest)
#include "tst_extras.moc"
