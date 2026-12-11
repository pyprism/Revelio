// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "animator.h"
#include "batch.h"
#include "clitool.h"
#include "commandline.h"
#include "dialogs.h"
#include "extraformats.h"
#include "fileops.h"
#include "imageview.h"
#include "filewatcher.h"
#include "mainwindow.h"
#include "metadata.h"
#include "playlist.h"
#include "tools.h"
#include "updatecheck.h"

#include <QAction>
#include <QClipboard>
#include <QFileDialog>
#include <QFileOpenEvent>
#include <QImageWriter>
#include <QImageReader>
#include <QSignalSpy>
#include <QThread>
#include <QWheelEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QListWidget>
#include <QMenu>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStorageInfo>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

// One test per fixed defect, so that none of them comes back.
// Thumbnails of a big folder: only what is near the view holds a picture.
struct ListProbe
{
    QListWidget *list = nullptr;
    int pictures() const
    {
        int n = 0;
        for (int i = 0; i < list->count(); ++i)
            n += list->item(i)->data(Qt::UserRole + 1).toBool();
        return n;
    }
};


class RegressionTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    static QImage solid(int width, int height, const QColor &color)
    {
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(color);
        return image;
    }
    // Noise-like content, so that it counts as detailed.
    static QImage pattern(int size, int seed)
    {
        QImage image(size, size, QImage::Format_RGB32);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const int cell = (x * 9 / size) * 31 + (y * 8 / size) * 17 + seed;
                const int v = (cell * 97) % 256;
                image.setPixel(x, y, qRgb(v, v, v));
            }
        return image;
    }
    static QString status(MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>("status")->text();
    }
    static ImageView *view(MainWindow &window) { return window.findChild<ImageView *>(); }
    static void trigger(MainWindow &window, const char *id)
    {
        window.findChild<QAction *>(id)->trigger();
    }
    template <typename Dialog, typename Handler>
    void answer(int delay, Handler handle)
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
        QTimer::singleShot(delay, timer, [timer] { timer->start(20); });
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
        // Native file dialogs cannot be answered from a test.
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }

    void init()
    {
        QSettings().clear();
        QSettings().setValue("slideshow/fullScreen", false);
    }

    // A dialog handler that never fired must not answer a later test's dialog.
    void cleanup()
    {
        const auto timers = findChildren<QTimer *>(Qt::FindDirectChildrenOnly);
        qDeleteAll(timers);
    }

    void i01_renameDuringSlideshowKeepsTheChosenFile()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(4, 4, Qt::blue).save(dir.filePath("b.png")));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        window.startSlideshow(std::chrono::seconds(1));
        answer<QInputDialog>(1500, [](QInputDialog *dialog) {
            dialog->setTextValue("renamed.png");
            dialog->accept();
        });
        trigger(window, "rename");
        QTRY_VERIFY(QFile::exists(dir.filePath("renamed.png")));
        QCOMPARE(QImage(dir.filePath("renamed.png")).pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(QFile::exists(dir.filePath("b.png")));
    }

    void i02_deleteDuringSlideshowKeepsTheListRight()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png", "c.png"})
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath(name)));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        window.startSlideshow(std::chrono::seconds(1));
        answer<QMessageBox>(1500, [](QMessageBox *box) { box->button(QMessageBox::Yes)->click(); });
        trigger(window, "delete");
        QTRY_VERIFY(!QFile::exists(dir.filePath("a.png")));
        window.stopSlideshow();
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("b.png - Revelio"));
        QVERIFY(status(window).startsWith("1 of 2"));
    }

    void i40_folderChangeDuringADialogDoesNotMoveTheTarget()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("b.png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("b.png")});
        QTRY_VERIFY(view(window)->hasImage());
        QTimer::singleShot(100, this, [&dir] {
            solid(4, 4, Qt::blue).save(dir.filePath("a.png")); // sorts before b
        });
        answer<QInputDialog>(900, [](QInputDialog *dialog) {
            dialog->setTextValue("c.png");
            dialog->accept();
        });
        trigger(window, "rename");
        QTRY_VERIFY(QFile::exists(dir.filePath("c.png")));
        QCOMPARE(QImage(dir.filePath("c.png")).pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(QFile::exists(dir.filePath("a.png")));
    }

    void i41_themeSettingIsApplied()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QSettings().setValue("view/theme", 2);
        MainWindow window;
        const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
        if (scheme == Qt::ColorScheme::Unknown)
            QSKIP("This platform plugin cannot change the color scheme");
        QCOMPARE(scheme, Qt::ColorScheme::Dark);
#else
        QSKIP("Themes need Qt 6.8");
#endif
    }

    void i60_closingTheWindowDuringABatchRenameIsSafe()
    {
        QTemporaryDir dir;
        for (const char *name : {"a.png", "b.png", "c.png"}) {
            QImage image(4, 4, QImage::Format_RGB32);
            image.fill(Qt::red);
            QVERIFY(image.save(dir.filePath(QString::fromLatin1(name))));
        }
        {
            MainWindow window;
            window.show();
            window.open({dir.filePath("a.png")});
            QTRY_VERIFY(view(window)->hasImage());
            QTRY_VERIFY(status(window).contains("of 3")); // the folder scan has ended
            window.findChild<QAction *>("selectAll")->trigger();
            answer<QInputDialog>(1500, [](QInputDialog *dialog) {
                dialog->setTextValue("renamed_{n}");
                dialog->accept();
            });
            window.findChild<QAction *>("batchRename")->trigger();
        } // closed while the renames may still be under way
        QTest::qWait(300); // their result arrives for a window that is gone
        // Whatever part of the renaming was done, no file was lost or made twice, and every
        // name is one of the originals or one the pattern gives.
        const QStringList names = QDir(dir.path()).entryList(QDir::Files, QDir::Name);
        QCOMPARE(names.size(), 3);
        for (const QString &name : names)
            QVERIFY2(QStringList({"a.png", "b.png", "c.png", "renamed_001.png", "renamed_002.png", "renamed_003.png"})
                         .contains(name),
                     qPrintable(name));
    }

    void i43_hoveredColorShowsReadableName()
    {
        MainWindow window;
        window.show();
        auto *label = window.statusBar()->findChild<QLabel *>("pixel");
        QVERIFY(label);
        emit view(window)->pixelHovered(QPoint(1, 2), QColor(255, 0, 0));
        QVERIFY(label->text().contains("#ff0000"));
        QVERIFY(label->text().contains("rgb(255, 0, 0)"));
        QVERIFY(label->text().contains("hsl(0, 100%, 50%)"));
        QVERIFY(label->text().contains("≈ red"));
        emit view(window)->pixelHovered(QPoint(1, 2), QColor(250, 140, 5));
        QVERIFY(label->text().contains("≈ orange"));
        emit view(window)->pixelHovered(QPoint(1, 2), QColor(0, 0, 0, 0));
        QVERIFY(label->text().contains("transparent"));
    }

    void i02_moveAndCopyDuringSlideshowUseTheChosenFile()
    {
        for (const char *action : {"moveTo", "copyTo"}) {
            QTemporaryDir dir, target;
            QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
            QVERIFY(solid(4, 4, Qt::blue).save(dir.filePath("b.png")));
            MainWindow window;
            window.show();
            window.open({dir.path()});
            QTRY_VERIFY(view(window)->hasImage());
            window.startSlideshow(std::chrono::seconds(1));
            const QString folder = target.path();
            answer<QMessageBox>(2500, [](QMessageBox *box) {
                qWarning("Unexpected message: %s", qPrintable(box->text()));
                box->accept();
            });
            answer<QFileDialog>(1500, [folder](QFileDialog *dialog) {
                dialog->setDirectory(folder);
                // The name box still holds what was typed for the old folder.
                dialog->findChild<QLineEdit *>()->clear();
                static_cast<QDialog *>(dialog)->done(QDialog::Accepted);
            });
            trigger(window, action);
            QTRY_VERIFY(QFile::exists(target.filePath("a.png")));
            QVERIFY(!QFile::exists(target.filePath("b.png")));
            QCOMPARE(QFile::exists(dir.filePath("a.png")), QByteArray(action) == "copyTo");
        }
    }

    void i03_linksAreNotDuplicates()
    {
        QTemporaryDir dir;
        const QString original = dir.filePath("o.png");
        QVERIFY(pattern(32, 1).save(original));
#ifdef Q_OS_UNIX // elsewhere QFile::link makes a shortcut file, not a link
        QVERIFY(QFile::link(original, dir.filePath("soft.png")));
        QVERIFY(Duplicates::exact({original, dir.filePath("soft.png")}).isEmpty());
#endif
        QVERIFY(Duplicates::exact({original, original}).isEmpty());
#ifdef Q_OS_UNIX
        QVERIFY(::link(QFile::encodeName(original), QFile::encodeName(dir.filePath("hard.png"))) == 0);
        QVERIFY(Duplicates::exact({original, dir.filePath("hard.png")}).isEmpty());
#endif
    }

    void i04_oneCopyOfAGroupSurvives()
    {
        QTemporaryDir dir;
        const QString a = dir.filePath("a.png"), b = dir.filePath("b.png");
        QVERIFY(pattern(16, 1).save(a));
        QVERIFY(QFile::copy(a, b));
        DuplicatesDialog dialog({{a, b}});
        dialog.show();
        auto *group = dialog.findChild<QTreeWidget *>()->topLevelItem(0);
        group->child(0)->setCheckState(0, Qt::Checked);
        group->child(1)->setCheckState(0, Qt::Checked);
        QString warning;
        answer<QMessageBox>(0, [&warning](QMessageBox *box) {
            warning = box->text();
            box->reject();
        });
        const auto buttons = dialog.findChildren<QPushButton *>();
        for (QPushButton *button : buttons) {
            if (button->text() == "Move Ticked to Trash")
                button->click();
        }
        QTRY_VERIFY(warning.contains("at least one"));
        QVERIFY(QFile::exists(a) && QFile::exists(b));
    }

    void i05_plainImagesAreNotSimilar()
    {
        QTemporaryDir dir;
        QVERIFY(solid(64, 64, Qt::red).save(dir.filePath("r.png")));
        QVERIFY(solid(64, 64, Qt::blue).save(dir.filePath("b.png")));
        QVERIFY(Duplicates::similar({dir.filePath("r.png"), dir.filePath("b.png")}, 6).isEmpty());
        // A resized copy of a detailed picture still matches.
        QVERIFY(pattern(180, 3).save(dir.filePath("p.png")));
        QVERIFY(pattern(180, 3).scaled(90, 90).save(dir.filePath("q.png")));
        QCOMPARE(Duplicates::similar({dir.filePath("p.png"), dir.filePath("q.png")}, 6).size(), 1);
    }

    void i06_failedFullDecodeIsReported()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("big.png");
        QVERIFY(solid(3000, 2000, Qt::red).save(path));
        MainWindow window;
        window.show();
        window.open({path});
        QTRY_VERIFY(view(window)->hasImage());
        QApplication::clipboard()->clear();
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("broken");
        file.close();
        bool warned = false;
        answer<QMessageBox>(0, [&warned](QMessageBox *box) {
            warned = true;
            box->accept();
        });
        trigger(window, "copyImage");
        QTRY_VERIFY(warned);
        QVERIFY(QApplication::clipboard()->image().isNull());
    }

    void i07_overwriteIsRecognisedThroughALink()
    {
        QTemporaryDir dir;
        const QString original = dir.filePath("o.png");
        QVERIFY(solid(4, 4, Qt::red).save(original));
#ifdef Q_OS_UNIX
        QVERIFY(QFile::link(original, dir.filePath("alias.png")));
        QVERIFY(FileOps::isSameFile(original, dir.filePath("alias.png")));
#endif
        QVERIFY(FileOps::isSameFile(original, original));
        QVERIFY(!FileOps::isSameFile(original, dir.filePath("new.png")));
    }

    void i08_closedImageStaysClosed()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 300; ++i)
            QVERIFY(solid(2, 2, Qt::red).save(dir.filePath(QString::number(i) + ".png")));
        for (const char *action : {"closeImage", "paste"}) {
            MainWindow window;
            window.show();
            window.open({dir.filePath("0.png")});
            QApplication::clipboard()->setImage(solid(7, 7, Qt::green));
            trigger(window, action);
            QTest::qWait(800); // long enough for a stale scan to arrive, if one could
            QCOMPARE(view(window)->path(), QString());
            QVERIFY(!status(window).contains("of"));
        }
    }

    void i09_sortingDuringAScanKeepsTheFolder()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 50; ++i)
            QVERIFY(solid(2, 2, Qt::red).save(dir.filePath(QString::number(i) + ".png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("0.png")});
        window.setSort(SortKey::Size);
        QTRY_VERIFY(status(window).contains("of 50"));
    }

    void i10_missingFileIsAnError()
    {
        QTemporaryDir dir;
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("real.png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("typo.png")});
        QTRY_COMPARE(view(window)->message(), QStringLiteral("File not found."));
        QTest::qWait(500);
        QCOMPARE(window.windowTitle(), QStringLiteral("typo.png - Revelio"));
    }

    void i11_editedFileIsReloaded()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("a.png");
        QVERIFY(solid(4, 4, Qt::red).save(path));
        MainWindow window;
        window.show();
        window.open({path});
        QTRY_VERIFY(view(window)->hasImage());
        QVERIFY(solid(6, 6, Qt::blue).save(path));
        QTRY_COMPARE(view(window)->imageSize(), QSize(6, 6));
        // And again, after the watch has been renewed.
        QVERIFY(solid(8, 8, Qt::green).save(path));
        QTRY_COMPARE(view(window)->imageSize(), QSize(8, 8));
    }

    void i12_subfolderChangesAreSeen()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("sub"));
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("sub/a.png")));
        MainWindow window;
        window.setRecursive(true, false);
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(status(window).contains("of 1"));
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("sub/b.png")));
        QTRY_VERIFY(status(window).contains("of 2"));
    }

    void i14_pageCounterIsForgotten()
    {
        MainWindow window;
        window.show();
        window.open({QStringLiteral(TEST_DATA_DIR "/pages.tiff")});
        QTRY_VERIFY(status(window).contains("page 1/2"));
        QApplication::clipboard()->setImage(solid(5, 5, Qt::red));
        trigger(window, "paste");
        QVERIFY(!status(window).contains("page"));
    }

    void i15_commandLineOptionsAreNotSaved()
    {
        MainWindow window;
        window.setSort(SortKey::Size, false);
        window.setRecursive(true, false);
        QVERIFY(!QSettings().contains("sort/key"));
        QVERIFY(!QSettings().contains("browse/recursive"));
    }

    void i18_filterWithoutMatchesIsNotAnEmptyFolder()
    {
        QTemporaryDir dir;
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("a.png")));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        answer<QInputDialog>(0, [](QInputDialog *dialog) {
            dialog->setTextValue("zzz");
            dialog->accept();
        });
        trigger(window, "filter");
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("b.png"))); // forces a rescan
        QTest::qWait(900);
        QTRY_COMPARE(view(window)->message(), QStringLiteral("No file matches the filter."));
    }

    void i13_suggestsAWritableFormat()
    {
        QTemporaryDir dir;
        QCOMPARE(FileOps::copySuggestion(dir.filePath("a.gif")), dir.filePath("a.png"));
        QCOMPARE(FileOps::copySuggestion(dir.filePath("a.svg")), dir.filePath("a.png"));
        QCOMPARE(FileOps::copySuggestion(dir.filePath("a.jpg")), dir.filePath("a.jpg"));
    }

    void i20_scrollBarEndsShowTheImageEdges()
    {
        ImageView view;
        view.resize(300, 300);
        view.show();
        LoadResult result;
        result.image = solid(1000, 1000, Qt::blue);
        result.fullSize = result.image.size();
        view.setImage(result);
        view.setScrollBars(true);
        view.actualSize();
        QScrollBar *horizontal = nullptr, *vertical = nullptr;
        for (QScrollBar *bar : view.findChildren<QScrollBar *>())
            (bar->orientation() == Qt::Horizontal ? horizontal : vertical) = bar;
        QVERIFY(horizontal->isVisible() && vertical->isVisible());
        const int thickness = vertical->width();
        // At the far ends the image edge sits at the edge of what the other bar leaves visible.
        horizontal->setValue(horizontal->maximum());
        vertical->setValue(vertical->maximum());
        const QPointF end = view.imageTransform().map(QPointF(1000, 1000));
        QVERIFY(qAbs(end.x() - (300 - thickness)) < 1.5);
        QVERIFY(qAbs(end.y() - (300 - thickness)) < 1.5);
        horizontal->setValue(0);
        vertical->setValue(0);
        const QPointF start = view.imageTransform().map(QPointF(0, 0));
        QVERIFY(qAbs(start.x()) < 1.5 && qAbs(start.y()) < 1.5);
        QCOMPARE(horizontal->pageStep(), 300 - thickness);
        QCOMPARE(vertical->pageStep(), 300 - thickness);
    }

    void i19_outsideFilesGoToAVisibleWindow()
    {
        QTemporaryDir dir;
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("b.png")));
        MainWindow first, second;
        first.show();
        second.show();
        first.close();
        QCOMPARE(MainWindow::target(), &second);
        MainWindow::openExternally({dir.filePath("a.png")});
        QCOMPARE(second.windowTitle(), QStringLiteral("a.png - Revelio"));
        QVERIFY(!first.isVisible());
        QFileOpenEvent event(dir.filePath("b.png"));
        QCoreApplication::sendEvent(qApp, &event);
        // Events that arrive together are opened together, a moment later.
        QTRY_COMPARE(second.windowTitle(), QStringLiteral("b.png - Revelio"));
        QCOMPARE(first.windowTitle(), QStringLiteral("Revelio"));
    }

    void i22_toolsStopWhenAsked()
    {
        QTemporaryDir dir;
        QVERIFY(pattern(32, 1).save(dir.filePath("a.png")));
        QVERIFY(QFile::copy(dir.filePath("a.png"), dir.filePath("b.png")));
        const QStringList files{dir.filePath("a.png"), dir.filePath("b.png")};
        const std::atomic_bool stop{true};
        QVERIFY(Duplicates::exact(files, &stop).isEmpty());
        QVERIFY(Duplicates::similar(files, 6, &stop).isEmpty());
        QCOMPARE(Duplicates::exact(files).size(), 1);
    }

    void i26_fileOperationsRunOffTheInterfaceThread()
    {
        QTemporaryDir dir;
        QVERIFY(solid(2, 2, Qt::red).save(dir.filePath("a.png")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        answer<QMessageBox>(0, [](QMessageBox *box) { box->button(QMessageBox::Yes)->click(); });
        trigger(window, "delete");
        // The result is applied later, through the event loop.
        QCOMPARE(window.windowTitle(), QStringLiteral("a.png - Revelio"));
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("Revelio"));
        QVERIFY(!QFile::exists(dir.filePath("a.png")));
    }

    void i20_fitWidthStartsAtTheTop()
    {
        LoadResult tall;
        tall.image = solid(100, 1000, Qt::red);
        ImageView widget;
        widget.resize(300, 300);
        widget.setImage(tall);
        widget.fitToWidth();
        widget.setImage(tall); // the next picture
        QCOMPARE(widget.imageTransform().map(QPointF(0, 0)).y(), 0.0);
        widget.panBy(QPointF(0, -100000)); // to the bottom
        widget.resize(300, 600);
        QCoreApplication::processEvents();
        widget.grab();
        const double bottom = widget.imageTransform().map(QPointF(0, 1000)).y();
        QVERIFY(bottom >= widget.height() - 0.5);
    }

    void i21_trackpadPansAndWheelZooms()
    {
        LoadResult big;
        big.image = solid(2000, 2000, Qt::red);
        ImageView widget;
        widget.resize(300, 300);
        widget.setImage(big);
        widget.actualSize();
        const QPointF at(150, 150);
        auto wheel = [&](QPoint pixels, QPoint angle, Qt::KeyboardModifiers keys,
                         Qt::ScrollPhase phase) {
            QWheelEvent event(at, at, pixels, angle, Qt::NoButton, keys, phase, false);
            QCoreApplication::sendEvent(&widget, &event);
        };
        // By default scrolling zooms, with any device.
        wheel({0, 30}, {0, 120}, Qt::NoModifier, Qt::ScrollUpdate);
        QCOMPARE(widget.zoom(), 1.25);
        widget.actualSize();
        widget.setScrollPans(true);
        const double zoom = widget.zoom();
        const QPointF before = widget.imageTransform().map(QPointF(0, 0));
        wheel({-10, -20}, {-40, -80}, Qt::NoModifier, Qt::ScrollUpdate);
        QCOMPARE(widget.zoom(), zoom);
        QCOMPARE(widget.imageTransform().map(QPointF(0, 0)) - before, QPointF(-10, -20));
        wheel({0, 30}, {0, 120}, Qt::ControlModifier, Qt::ScrollUpdate);
        QVERIFY(widget.zoom() > zoom);
        const double zoomed = widget.zoom();
        wheel({}, {0, 120}, Qt::NoModifier, Qt::NoScrollPhase);
        QCOMPARE(widget.zoom(), zoomed * 1.25);
        // A mouse wheel on macOS carries pixel deltas as well; it must still zoom.
        wheel({0, 10}, {0, 120}, Qt::NoModifier, Qt::NoScrollPhase);
        QCOMPARE(widget.zoom(), zoomed * 1.25 * 1.25);
    }

    void i23_orientationMatchesQt_data()
    {
        QTest::addColumn<int>("orientation");
        for (int i = 1; i <= 8; ++i)
            QTest::newRow(qPrintable(QString::number(i))) << i;
    }

    void i23_orientationMatchesQt()
    {
        QFETCH(int, orientation);
        const QString path = QStringLiteral(TEST_DATA_DIR "/orient%1.jpg").arg(orientation);
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QImage expected = reader.read();
        const LoadResult result = ImageLoader::decode(path);
        QCOMPARE(result.size(), expected.size());
        for (const QPoint &at : {QPoint(4, 4), QPoint(expected.width() - 5, 4),
                                 QPoint(4, expected.height() - 5),
                                 QPoint(expected.width() - 5, expected.height() - 5)})
            QCOMPARE(result.image.pixel(at), expected.pixel(at));
    }

    void i24_framesDoNotPileUp()
    {
        Animator animator(QStringLiteral(TEST_DATA_DIR "/anim.gif"), "gif");
        QSignalSpy spy(&animator, &Animator::frame);
        QThread::msleep(700); // the interface is busy; frames are 100 ms apart
        QCoreApplication::processEvents();
        QCOMPARE(spy.count(), 1);
        QTRY_VERIFY(spy.count() >= 3); // and playback carries on
    }

    void i25_zoomingAPageLoadsThatPage()
    {
        MainWindow window;
        window.resize(300, 300);
        window.show();
        window.open({QStringLiteral(TEST_DATA_DIR "/bigpages.tiff")});
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "nextPage");
        QTRY_COMPARE(view(window)->page(), 1);
        QVERIFY(view(window)->image().width() < 3000); // decoded for the screen
        trigger(window, "actualSize");
        QTRY_COMPARE(view(window)->image().width(), 3000);
        QCOMPARE(view(window)->image().pixelColor(5, 5), QColor(Qt::blue));
    }

    // Zooming in while the next page is on its way must not bring the old page back.
    void i25b_zoomingDuringAPageChangeKeepsTheNewPage()
    {
        MainWindow window;
        window.resize(300, 300);
        window.show();
        window.open({QStringLiteral(TEST_DATA_DIR "/bigpages.tiff")});
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "nextPage");
        trigger(window, "actualSize"); // before page 2 has arrived
        QTRY_COMPARE(view(window)->page(), 1);
        QTest::qWait(300);
        QCOMPARE(view(window)->page(), 1);
        trigger(window, "actualSize");
        QTRY_COMPARE(view(window)->image().width(), 3000);
        QCOMPARE(view(window)->image().pixelColor(5, 5), QColor(Qt::blue));
    }

    void i28_hugeSvgIsNotRendered()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("huge.svg"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<svg xmlns='http://www.w3.org/2000/svg' width='100000' height='100000'/>");
        file.close();
        QImageReader::setAllocationLimit(1024);
        ImageView widget;
        widget.setImage(ImageLoader::decode(file.fileName()));
        QVERIFY(widget.hasImage());
        QVERIFY(widget.renderedImage().isNull());
    }

    void i16_nothingActsOnPixelsOfAnotherFile()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("a.png")));
        QVERIFY(solid(4, 4, Qt::blue).save(dir.filePath("b.png")));
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        trigger(window, "lockView"); // keeps the old picture up while loading
        QApplication::clipboard()->clear();
        trigger(window, "next");
        trigger(window, "copyImage"); // b has not arrived yet
        QVERIFY(QApplication::clipboard()->image().isNull());
        QTRY_COMPARE(view(window)->path(), dir.filePath("b.png"));
    }

    void i17_renamingAnAnimationKeepsItPlaying()
    {
        QTemporaryDir dir;
        QVERIFY(QFile::copy(QStringLiteral(TEST_DATA_DIR "/anim.gif"), dir.filePath("a.gif")));
        MainWindow window;
        window.show();
        window.open({dir.filePath("a.gif")});
        QTRY_VERIFY(view(window)->isAnimated());
        answer<QInputDialog>(0, [](QInputDialog *dialog) {
            dialog->setTextValue("z.gif");
            dialog->accept();
        });
        trigger(window, "rename");
        QTRY_COMPARE(view(window)->path(), dir.filePath("z.gif"));
        QTRY_VERIFY(view(window)->isAnimated());
        const QColor first = view(window)->image().pixelColor(0, 0);
        QTRY_VERIFY(view(window)->image().pixelColor(0, 0) != first);
    }

    void i44_fitOptionOverridesTheSavedViewForOneRun()
    {
        QSettings().setValue("view/fit", int(ImageView::Fit::Width));
        QSettings().setValue("view/zoom", 250.0);
        QTemporaryDir dir;
        QVERIFY(solid(40, 30, Qt::red).save(dir.filePath("a.png")));
        {
            MainWindow window;
            window.fitForThisRun();
            window.show();
            window.open({dir.filePath("a.png")});
            QTRY_VERIFY(view(window)->hasImage());
            QCOMPARE(view(window)->fitMode(), ImageView::Fit::Window);
            window.close();
        }
        QCOMPARE(QSettings().value("view/fit").toInt(), int(ImageView::Fit::Width));
        QCOMPARE(QSettings().value("view/zoom").toDouble(), 250.0);
        // A fit mode chosen by hand is remembered as usual.
        MainWindow window;
        window.fitForThisRun();
        window.show();
        trigger(window, "fitHeight");
        window.close();
        QCOMPARE(QSettings().value("view/fit").toInt(), int(ImageView::Fit::Height));
    }

    void i45_extraFormatsAreRecognizedWithoutAFileName()
    {
        QCOMPARE(ExtraFormats::suffixFromContent("#?RADIANCE\n"), QByteArray("hdr"));
        QCOMPARE(ExtraFormats::suffixFromContent("#?RGBE\n"), QByteArray("hdr"));
        // Qt may read these itself on some systems; then it has already named them.
        QCOMPARE(ExtraFormats::suffixFromContent("8BPS...."), QByteArray("psd"));
        QCOMPARE(ExtraFormats::suffixFromContent("DDS ...."), QByteArray("dds"));
        const QByteArray avif("\0\0\0\x18" "ftypmif1\0\0\0\0mif1avif", 24);
        QCOMPARE(ExtraFormats::suffixFromContent(avif),
                 ExtraFormats::isExtraSuffix("avif") ? QByteArray("avif") : QByteArray());
        for (const QByteArray &other : {QByteArray(), QByteArray("8"), QByteArray("DD"), QByteArray("#?R"),
                                        QByteArray("plain text, not a picture"),
                                        QByteArray("\0\0\0\x18" "ftyp", 8),
                                        QByteArray("\xff\xff\xff\xff" "ftypisom", 12),
                                        QByteArray("II*\0\x08\0\0\0", 8)})
            QVERIFY2(ExtraFormats::suffixFromContent(other).isEmpty(), other.toHex().constData());
    }

    void i46_movingToAnotherVolumeKeepsTheModificationTime()
    {
        // Needs a second file system: /dev/shm on Linux, or any folder named here.
        QString other = qEnvironmentVariable("REVELIO_OTHER_VOLUME", QStringLiteral("/dev/shm"));
        QTemporaryDir dir;
        QTemporaryDir far(other + "/revelio-XXXXXX");
        if (!far.isValid() || QStorageInfo(far.path()).device() == QStorageInfo(dir.path()).device())
            QSKIP("No second volume to move to.");
        const QDateTime old(QDate(2001, 2, 3), QTime(4, 5, 6));
        for (const bool readOnly : {false, true}) {
            const QString source = dir.filePath(readOnly ? "b.png" : "a.png");
            QVERIFY(solid(4, 4, Qt::red).save(source));
            QFile file(source);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(old, QFileDevice::FileModificationTime));
            file.close();
            if (readOnly)
                QVERIFY(file.setPermissions(QFileDevice::ReadOwner));
            const QFileDevice::Permissions before = QFile::permissions(source);
            QString moved;
            QCOMPARE(FileOps::moveTo(source, far.path(), &moved), QString());
            QVERIFY(!QFileInfo::exists(source));
            QCOMPARE(QFileInfo(moved).lastModified(), old);
            QCOMPARE(QFile::permissions(moved), before);
            QString copied;
            QCOMPARE(FileOps::copyTo(moved, dir.path(), &copied), QString());
            QCOMPARE(QFileInfo(copied).lastModified(), old);
            QCOMPARE(QFile::permissions(copied), before);
        }
    }

    void i61_fileOperationsWaitWhileTheOldImageIsStillShown()
    {
        QTemporaryDir dir;
        QImage image(6000, 6000, QImage::Format_RGB32);
        image.fill(Qt::red);
        for (const char *name : {"a.png", "b.png"})
            QVERIFY(image.save(dir.filePath(QString::fromLatin1(name))));
        MainWindow window;
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        window.findChild<QAction *>("next")->trigger();
        // With the fade, a.png stays on screen while b.png loads: nothing may touch b.png yet.
        QVERIFY(view(window)->path() != dir.filePath("b.png"));
        bool asked = false;
        QTimer::singleShot(0, [&] {
            for (QWidget *widget : QApplication::topLevelWidgets())
                if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                    asked = true;
                    box->reject();
                }
        });
        window.findChild<QAction *>("trash")->trigger();
        QTest::qWait(50);
        QVERIFY(!asked);
        QVERIFY(QFile::exists(dir.filePath("b.png")));
        // Once b.png is on screen it can be acted on again.
        QTRY_COMPARE(view(window)->path(), dir.filePath("b.png"));
        QSettings().setValue("confirm/trash", true);
        QTimer::singleShot(0, [&] {
            for (QWidget *widget : QApplication::topLevelWidgets())
                if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                    asked = true;
                    box->reject();
                }
        });
        window.findChild<QAction *>("trash")->trigger();
        QTest::qWait(50);
        QVERIFY(asked);
    }

    void i62_noIconIsLookedUpWithAnEmptyName()
    {
        static QStringList messages;
        messages.clear();
        const QtMessageHandler previous = qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &text) {
            messages << text;
        });
        {
            MainWindow window;
            window.show();
            window.findChild<QAction *>("fileList")->setChecked(true);
            QTest::qWait(100);
        }
        qInstallMessageHandler(previous);
        for (const QString &text : std::as_const(messages))
            QVERIFY2(!text.contains(QLatin1String("icons/ui/.svg")), qPrintable(text));
    }

    void i63_thumbnailCacheFollowsTheImageCacheSetting()
    {
        QSettings().setValue("cache/images", 64);
        QSettings().setValue("memory/low", false);
        MainWindow window;
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        auto cost = [&] { return window.thumbnailCacheLimitKiB(); };
        QCOMPARE(cost(), 16 * 1024); // a quarter of 64 MB
        QSettings().setValue("cache/images", 0); // no image cache: still room for one thumbnail
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QVERIFY(cost() >= 1024);
        QSettings().setValue("cache/images", 400);
        QSettings().setValue("memory/low", true); // low memory keeps it small
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QVERIFY(cost() <= 12 * 1024);
    }

    void i64_gridMakesPicturesOnlyNearTheView()
    {
        QImage image(32, 32, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QTemporaryDir dir;
        for (int i = 0; i < 600; ++i)
            QVERIFY(image.save(dir.filePath(QStringLiteral("i%1.png").arg(i, 4, 10, QLatin1Char('0')))));
        MainWindow window;
        window.resize(900, 700);
        window.show();
        window.open({dir.filePath("i0000.png")});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_VERIFY(status(window).contains("of 600"));
        window.findChild<QAction *>("fileListGrid")->trigger(); // shows the list as a grid
        ListProbe probe;
        for (auto *list : window.findChildren<QListWidget *>())
            if (!probe.list || list->count() > probe.list->count())
                probe.list = list;
        QTRY_COMPARE(probe.list->count(), 600);
        QTest::qWait(1500);
        QVERIFY2(probe.pictures() > 0 && probe.pictures() < 300, qPrintable(QString::number(probe.pictures())));
        // After going to the end, the top rows let go of theirs.
        probe.list->verticalScrollBar()->setValue(probe.list->verticalScrollBar()->maximum());
        QTRY_VERIFY(probe.list->item(0)->data(Qt::UserRole + 1).toBool() == false);
        QTRY_VERIFY(probe.list->item(599)->data(Qt::UserRole + 1).toBool());
        QVERIFY(probe.pictures() < 300);
    }

    void i66_gridCellsAreBigEnoughForThePictureAndName()
    {
        QImage image(64, 64, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QTemporaryDir dir;
        for (int i = 0; i < 6; ++i)
            QVERIFY(image.save(dir.filePath(QStringLiteral("i%1.png").arg(i))));
        MainWindow window;
        window.resize(900, 700);
        window.show();
        window.open({dir.filePath("i0.png")});
        QTRY_VERIFY(view(window)->hasImage());
        window.findChild<QAction *>("fileList")->trigger(); // the list is made in list mode first
        ListProbe probe;
        for (auto *list : window.findChildren<QListWidget *>())
            if (!probe.list || list->count() > probe.list->count())
                probe.list = list;
        QTRY_COMPARE(probe.list->count(), 6);
        window.findChild<QAction *>("fileListGrid")->trigger();
        // Rows sized for the small list pictures would cut the thumbnail and hide the name.
        QTRY_VERIFY2(probe.list->visualItemRect(probe.list->item(2)).height() >= 96,
                     qPrintable(QString::number(probe.list->visualItemRect(probe.list->item(2)).height())));
    }

    void i67_aWindowClosedRightAfterOpeningIsSafe()
    {
        // Work on other threads (the file size, the recent files) finds the window gone.
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::green);
        QTemporaryDir dir;
        QVERIFY(image.save(dir.filePath("a.png")));
        for (int i = 0; i < 40; ++i) {
            auto *window = new MainWindow;
            window->show();
            window->open({dir.filePath("a.png")});
            QTest::qWait(i % 4); // sometimes before the picture is shown, sometimes after
            delete window;
        }
        QTest::qWait(200); // whatever was still running has finished
    }

    void i68_aFileWatcherGoneLeavesTheEventLoopAlone()
    {
        // On Windows the system watcher puts a native event filter in the event loop of the
        // thread that makes it and takes it out of the loop of the thread that deletes it.
        // Made on this thread and deleted on its own, it left this loop calling a deleted
        // filter at the next system message: every window test crashed there.
        QTemporaryDir dir;
        for (int i = 0; i < 5; ++i) {
            auto *watcher = new FileWatcher;
            QSignalSpy watched(watcher, &FileWatcher::foldersWatched);
            watcher->setFolders({dir.path()});
            QTRY_COMPARE(watched.count(), 1);
            delete watcher;
            QTest::qWait(50); // this loop's messages pass its native event filters
        }
    }

    void i65_changedFileGetsANewThumbnailAndBrokenOnesAreNotRetried()
    {
        QTemporaryDir dir;
        QImage red(32, 32, QImage::Format_RGB32), green(48, 48, QImage::Format_RGB32);
        red.fill(Qt::red);
        green.fill(Qt::green);
        QVERIFY(red.save(dir.filePath("a.png")));
        QFile broken(dir.filePath("b.png")); // not an image
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("not a picture");
        broken.close();
        MainWindow window;
        window.resize(900, 700);
        window.show();
        window.open({dir.filePath("a.png")});
        QTRY_VERIFY(view(window)->hasImage());
        window.findChild<QAction *>("fileList")->trigger();
        ListProbe probe;
        for (auto *list : window.findChildren<QListWidget *>())
            if (!probe.list || list->count() > probe.list->count())
                probe.list = list;
        QTRY_COMPARE(probe.list->count(), 2);
        QTRY_VERIFY(probe.list->item(0)->data(Qt::UserRole + 1).toBool());
        QVERIFY(!probe.list->item(1)->data(Qt::UserRole + 1).toBool()); // no picture for it
        const QImage before = probe.list->item(0)->icon().pixmap(QSize(32, 32)).toImage();
        // The file is overwritten: the next look makes the picture again.
        QTest::qWait(1100); // a later modification time
        QVERIFY(green.save(dir.filePath("a.png")));
        probe.list->item(0)->setIcon(QIcon());
        probe.list->item(0)->setData(Qt::UserRole + 1, false);
        QMetaObject::invokeMethod(&window, "requestThumbnails", Qt::DirectConnection);
        QTRY_VERIFY(probe.list->item(0)->data(Qt::UserRole + 1).toBool());
        QTRY_VERIFY(probe.list->item(0)->icon().pixmap(QSize(32, 32)).toImage().pixelColor(16, 16) == QColor(Qt::green));
        QVERIFY(before.pixelColor(16, 16) == QColor(Qt::red));
    }

    // macOS put "Install Command Line Tool…" in the application menu twice: the
    // action stayed in its first menu after the menus were arranged again.
    void roleActionsAreInOneMenuOnly()
    {
        MainWindow window;
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->menuRole() == QAction::NoRole || action->menuRole() == QAction::TextHeuristicRole)
                continue;
            int menus = 0;
            for (QMenu *menu : window.findChildren<QMenu *>())
                menus += menu->actions().contains(action) ? 1 : 0;
            QVERIFY2(menus <= 1, qPrintable(action->objectName()));
        }
    }

    // --- found in a read of the source ---

    void nameFilterSurvivesOpeningFiles()
    {
        Playlist list;
        list.setFilter("cat");
        list.clear();
        list.set({"/x/cat1.png", "/x/dog1.png", "/x/cat2.png"});
        QCOMPARE(list.filter(), QStringLiteral("cat"));
        QCOMPARE(list.count(), 2);
    }

    void renameGoesInAnOrderThatNeverTakesAFreeName()
    {
        QTemporaryDir dir;
        const QStringList paths{dir.filePath("1.png"), dir.filePath("2.png"), dir.filePath("3.png")};
        for (const QString &path : paths)
            QVERIFY(solid(4, 4, Qt::red).save(path));
        // 1 -> 2, 2 -> 3, 3 -> 4: each takes the name of the next one.
        const QStringList names{"2.png", "3.png", "4.png"};
        QVERIFY(Batch::checkNames(paths, names).isEmpty());
        const QList<int> order = Batch::renameOrder(paths, names);
        QCOMPARE(order, (QList<int>{2, 1, 0}));
        for (int i : order)
            QCOMPARE(FileOps::rename(paths.at(i), names.at(i)), QString());
        for (const char *name : {"2.png", "3.png", "4.png"})
            QVERIFY(QFileInfo::exists(dir.filePath(name)));
        // Two files swapping names cannot be done one after the other.
        QVERIFY(Batch::renameOrder({dir.filePath("a.png"), dir.filePath("b.png")}, {"b.png", "a.png"}).isEmpty());
        QVERIFY(!Batch::checkNames({dir.filePath("a.png"), dir.filePath("b.png")}, {"b.png", "a.png"}).isEmpty());
    }

    void copiesCarryNoTextFromTheOriginal()
    {
        QImage image = solid(16, 16, Qt::red);
        image.setText(QStringLiteral("XML:com.adobe.xmp"),
                      QStringLiteral("<x:xmpmeta><exif:GPSLatitude>51,30N</exif:GPSLatitude></x:xmpmeta>"));
        image.setText(QStringLiteral("Description"), QStringLiteral("a secret place"));
        QTemporaryDir dir;
        for (const char *name : {"copy.png", "copy.jpg"}) {
            QVERIFY(FileOps::save(image, dir.filePath(name)).isEmpty());
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray bytes = file.readAll();
            QVERIFY2(!bytes.contains("GPSLatitude") && !bytes.contains("secret place"), name);
        }
        // The picture itself is still there, and the original keeps its text.
        QCOMPARE(QImage(dir.filePath("copy.png")).pixelColor(3, 3), QColor(Qt::red));
        QCOMPARE(image.textKeys().size(), 2);
        // Batch conversion writes no text either.
        const QString source = dir.filePath("source.png");
        QVERIFY(image.save(source));
        Batch::ConvertOptions options;
        options.format = "png";
        options.folder = dir.filePath("out");
        QString written;
        QCOMPARE(Batch::convert(source, options, &written), QString());
        QFile converted(written);
        QVERIFY(converted.open(QIODevice::ReadOnly));
        QVERIFY(!converted.readAll().contains("secret place"));
    }

    void locationInXmpCountsAsALocation()
    {
        if (!canCopyMetadata())
            QSKIP("This build reads no metadata.");
        QTemporaryDir dir;
        const QString plain = dir.filePath("plain.jpg"), path = dir.filePath("xmp.jpg");
        QVERIFY(solid(16, 16, Qt::blue).save(plain));
        QFile in(plain);
        QVERIFY(in.open(QIODevice::ReadOnly));
        const QByteArray jpeg = in.readAll();
        // An XMP packet with a position, as an APP1 segment right after the start of the file.
        QByteArray packet("http://ns.adobe.com/xap/1.0/\0", 29);
        packet += "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>"
                  "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF "
                  "xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
                  "<rdf:Description rdf:about=\"\" xmlns:exif=\"http://ns.adobe.com/exif/1.0/\">"
                  "<exif:GPSLatitude>51,30.0N</exif:GPSLatitude>"
                  "<exif:GPSLongitude>0,7.5W</exif:GPSLongitude>"
                  "</rdf:Description></rdf:RDF></x:xmpmeta><?xpacket end=\"w\"?>";
        QByteArray segment("\xff\xe1", 2);
        segment += char((packet.size() + 2) >> 8);
        segment += char((packet.size() + 2) & 255);
        segment += packet;
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(jpeg.left(2) + segment + jpeg.mid(2));
        out.close();
        QVERIFY(readExifSummary(path).hasGps);
        const auto position = gpsPosition(path);
        QVERIFY(position.has_value());
        QVERIFY(qAbs(position->first - 51.5) < 0.001);
        QVERIFY(qAbs(position->second + 0.125) < 0.001);
        QVERIFY(!readExifSummary(plain).hasGps);
    }

    void slideshowIntervalOfAForwardedRequestKeepsTheMinimum()
    {
        CommandLine::Request request;
        request.slideshow = true;
        request.intervalMs = 150;
        QJsonObject object = request.toJson();
        object[QStringLiteral("intervalMs")] = 1;
        const auto parsed = CommandLine::Request::fromJson(object);
        QVERIFY(parsed.has_value());
        QCOMPARE(parsed->intervalMs, int(CommandLine::kMinimumInterval * 1000));
        object[QStringLiteral("intervalMs")] = 0; // the window's own interval
        QCOMPARE(CommandLine::Request::fromJson(object)->intervalMs, 0);
    }

    void aLinkWithRevelioInItsNameAloneIsNotOurs()
    {
#ifdef Q_OS_WIN
        QSKIP("Windows has no command link to replace.");
#endif
        QTemporaryDir dir;
        QFile revelio(dir.filePath("Revelio-1.AppImage"));
        QVERIFY(revelio.open(QIODevice::WriteOnly));
        revelio.close();
        QFile other(dir.filePath("revelio-helper"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.close();
        const QString to = dir.filePath("bin/revelio");
        QDir().mkpath(dir.filePath("bin"));
        QVERIFY(QFile::link(other.fileName(), to));
        QVERIFY(CommandLineTool::install(revelio.fileName(), to).contains("left alone"));
        QCOMPARE(QFileInfo(to).symLinkTarget(), other.fileName());
    }

    void histogramOfARegionCountsOnlyThatRegion()
    {
        QImage image(20, 10, QImage::Format_RGB32);
        image.fill(Qt::red);
        for (int y = 0; y < 10; ++y)
            for (int x = 10; x < 20; ++x)
                image.setPixel(x, y, qRgb(0, 0, 255));
        const Histogram whole = Histogram::of(image);
        QCOMPARE(whole.red[255], 100u);
        QCOMPARE(whole.blue[255], 100u);
        const Histogram right = Histogram::of(image, QRect(10, 0, 10, 10));
        QCOMPARE(right.red[255], 0u);
        QCOMPARE(right.blue[255], 100u);
    }

    void sizeOfBuiltInFormatsComesFromTheHeader()
    {
        QTemporaryDir dir;
        // Only headers: a decode would fail, so the size must have been read from the start.
        QByteArray dds(128, '\0');
        dds.replace(0, 4, "DDS ");
        dds[12] = 0x20; // height 32
        dds[16] = 0x40; // width 64
        QFile file(dir.filePath("a.dds"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(dds);
        file.close();
        QCOMPARE(ExtraFormats::size(file.fileName()), QSize(64, 32));
        QByteArray psd(26, '\0');
        psd.replace(0, 4, "8BPS");
        psd[5] = 1;
        psd[17] = 0x30; // height 48
        psd[21] = 0x50; // width 80
        QFile second(dir.filePath("a.psd"));
        QVERIFY(second.open(QIODevice::WriteOnly));
        second.write(psd);
        second.close();
        QCOMPARE(ExtraFormats::size(second.fileName()), QSize(80, 48));
    }

    void duplicatesAreTrashedByTheWindowNotByTheDialog()
    {
        QTemporaryDir dir;
        const QString a = dir.filePath("a.png"), b = dir.filePath("b.png");
        QVERIFY(solid(4, 4, Qt::red).save(a));
        QVERIFY(solid(4, 4, Qt::red).save(b));
        DuplicatesDialog dialog({{a, b}});
        QSignalSpy spy(&dialog, &DuplicatesDialog::trashRequested);
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        tree->topLevelItem(0)->child(1)->setCheckState(0, Qt::Checked);
        QPushButton *trash = nullptr;
        for (auto *button : dialog.findChildren<QPushButton *>()) {
            if (button->text().contains("Trash"))
                trash = button;
        }
        QVERIFY(trash);
        trash->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().toStringList(), QStringList{b});
        QVERIFY(QFileInfo::exists(b)); // the dialog moved nothing itself
    }

    void filesArrivingWhileGatheringKeepTheCurrentPicture()
    {
        QTemporaryDir dir;
        QStringList files;
        for (const char *name : {"a.png", "b.png", "c.png"}) {
            files << dir.filePath(name);
            QVERIFY(solid(8, 8, Qt::green).save(files.last()));
        }
        MainWindow window;
        window.show();
        CommandLine::Request request;
        request.gather = true;
        request.paths = {files.at(0), files.at(1)};
        window.openRequest(request);
        QTRY_VERIFY(window.windowTitle().contains("a.png"));
        trigger(window, "next");
        QTRY_VERIFY(window.windowTitle().contains("b.png"));
        request.paths = files; // a newcomer joined
        window.openRequest(request);
        QTest::qWait(300);
        QTRY_VERIFY(window.windowTitle().contains("b.png"));
        QVERIFY(!window.windowTitle().contains("a.png"));
    }

    void updateCheckComparesVersionsAndTrustsOnlyItsOwnPages()
    {
        QVERIFY(UpdateCheck::isNewer("1.2.4", "1.2.3"));
        QVERIFY(UpdateCheck::isNewer("v1.10.0", "1.9.9"));
        QVERIFY(!UpdateCheck::isNewer("1.2.3", "1.2.3"));
        QVERIFY(UpdateCheck::isNewer("1.2.4", "1.2.3-dev"));
        QVERIFY(!UpdateCheck::isNewer("1.2.3", "1.2.3-dev")); // a dev build of 1.2.3 is not behind 1.2.3
        QVERIFY(!UpdateCheck::isNewer("nonsense", "1.2.3"));
        const UpdateCheck::Release release =
            UpdateCheck::parse(QUrl("https://github.com/pyprism/Revelio/releases/tag/v2.0.1"));
        QVERIFY(release.valid());
        QCOMPARE(release.version, QStringLiteral("2.0.1"));
        // A page elsewhere, or one that is no release, is never offered.
        QVERIFY(!UpdateCheck::parse(QUrl("https://evil.example/pyprism/Revelio/releases/tag/v2.0.1")).valid());
        QVERIFY(!UpdateCheck::parse(QUrl("https://github.com/pyprism/Revelio/releases")).valid());
        QVERIFY(!UpdateCheck::parse(QUrl("https://github.com/pyprism/Revelio/releases/tag/nightly")).valid());
        QVERIFY(!UpdateCheck::parse(QUrl()).valid());
    }

    void steppingThroughAFolderDoesNotFlashTheNoImageText()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 5; ++i)
            QVERIFY(solid(64, 64, Qt::blue).save(dir.filePath(QString::number(i) + ".png")));
        QSettings().setValue("view/fade", false); // with the fade, the old image stays until the next is ready
        MainWindow window;
        window.show();
        window.open({dir.filePath("0.png")});
        QTRY_VERIFY(view(window)->hasImage());
        for (int i = 1; i < 5; ++i) {
            trigger(window, "next");
            // The next image is still loading: the view shows nothing, not the empty-view text.
            QVERIFY(!view(window)->showsPlaceholder());
            QVERIFY(!view(window)->message().contains("No image"));
            QTRY_VERIFY(view(window)->hasImage());
        }
        QSettings().remove("view/fade");
    }
};

QTEST_MAIN(RegressionTest)
#include "tst_regressions.moc"
