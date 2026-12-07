// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "colorvision.h"
#include "colorvisiondialog.h"
#include "dialogs.h"
#include "imageloader.h"
#include "imageview.h"
#include "mainwindow.h"
#include "ui/canvasmarks.h"
#include "ui/commandpalette.h"
#include "ui/controlbar.h"
#include "ui/overlay.h"
#include "ui/panelheader.h"
#include "ui/shortcutsheet.h"
#include "ui/startscreen.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDockWidget>
#include <QFile>
#include <QImage>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QSlider>
#include <QMimeData>
#include <QTableWidget>
#include <QTimer>
#include <QListView>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

#include <functional>

// The interface around the image: controls, messages, start screen, palette, keys.
class UiTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;
    QTemporaryDir m_dir; // a.png, b.png, c.png

    static ImageView *view(const MainWindow &window) { return window.findChild<ImageView *>(); }
    static QString status(const MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>(QStringLiteral("status"))->text();
    }
    static QAction *action(const MainWindow &window, const QString &id)
    {
        return window.findChild<QAction *>(id);
    }
    static Overlay *overlay(const MainWindow &window, const QString &name)
    {
        return window.findChild<Overlay *>(name);
    }
    void openFolder(MainWindow &window)
    {
        window.open({m_dir.path()});
        QTRY_VERIFY(view(window)->hasImage());
        QTRY_COMPARE(status(window).left(6), QStringLiteral("1 of 3"));
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(Qt::green);
        for (const char *name : {"a.png", "b.png", "c.png"})
            QVERIFY(image.save(m_dir.filePath(QString::fromLatin1(name))));
    }

    void init()
    {
        QSettings().clear();
        ColorVision::setDisplay({}); // shared by every window
        Overlay::setAnimated(false); // no waiting for fades
    }

    // ------------------------------------------------------------ messages

    void messagesShowOnTheImageAlsoInFullScreen()
    {
        MainWindow window;
        window.show();
        auto *toast = window.findChild<Toast *>();
        QVERIFY(toast);
        window.notify(QStringLiteral("Copied"));
        QCOMPARE(toast->text(), QStringLiteral("Copied"));
        QVERIFY(toast->isVisible());
        QVERIFY(window.statusBar()->currentMessage().isEmpty()); // the info line stays readable
        action(window, QStringLiteral("fullScreen"))->trigger();
        QTRY_VERIFY(window.isFullScreen());
        window.notify(QStringLiteral("Still seen"));
        QCOMPARE(toast->text(), QStringLiteral("Still seen"));
        QVERIFY(toast->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!toast->isVisible(), 4000); // and goes away by itself
    }

    void keyboardZoomSaysHowFar()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        action(window, QStringLiteral("actualSize"))->trigger();
        QTRY_COMPARE(window.findChild<Toast *>()->text(), QStringLiteral("Zoom 100%"));
    }

    // ------------------------------------------------------------ controls

    void controlsComeWithTheMouseAndGo()
    {
        MainWindow window;
        window.resize(800, 600);
        window.show();
        auto *controls = window.findChild<ControlBar *>();
        QVERIFY(controls);
        QTest::mouseMove(view(window), QPoint(100, 100));
        QVERIFY(!controls->isVisible()); // nothing to control yet
        openFolder(window);
        QTest::mouseMove(view(window), QPoint(120, 120));
        QTRY_VERIFY(controls->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!controls->isVisible(), 4000);
        // Pinned, they stay.
        action(window, QStringLiteral("pinControls"))->trigger();
        QTRY_VERIFY(controls->isVisible());
        QTest::qWait(2500);
        QVERIFY(controls->isVisible());
    }

    void controlButtonsRunTheirCommands()
    {
        MainWindow window;
        window.resize(800, 600);
        window.show();
        openFolder(window);
        auto *controls = window.findChild<ControlBar *>();
        QVERIFY(controls);
        QToolButton *next = controls->findChild<QToolButton *>(QStringLiteral("next"));
        QVERIFY(next);
        QVERIFY(next->toolTip().startsWith(QStringLiteral("Next (")));
        QCOMPARE(next->focusPolicy(), Qt::NoFocus); // the keys stay with the image
        next->click();
        QTRY_COMPARE(status(window).left(6), QStringLiteral("2 of 3"));
        auto *info = controls->findChild<QToolButton *>(QStringLiteral("information"));
        QVERIFY(info);
        info->click();
        QTRY_VERIFY(window.findChild<QDockWidget *>(QStringLiteral("metadata"))->isVisible());
        QVERIFY(info->isChecked());
    }

    void infoLineShowsTheFacts()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        const QString facts = window.statusBar()->findChild<QLabel *>(QStringLiteral("fileInfo"))->text();
        QVERIFY2(facts.contains(QStringLiteral("a.png")) && facts.contains(QStringLiteral("20 × 20")), qPrintable(facts));
        // The pixel readout comes with the pointer on the image.
        auto *pixel = window.statusBar()->findChild<QLabel *>(QStringLiteral("pixel"));
        QVERIFY(!pixel->isVisible());
        QTest::mouseMove(view(window), view(window)->rect().center() - QPoint(3, 3));
        QTest::mouseMove(view(window), view(window)->rect().center()); // a move, wherever the pointer was
        QTRY_VERIFY2(pixel->isVisible(), qPrintable(pixel->text() + " / " + QString::number(view(window)->width())));
        // The info line can go.
        action(window, QStringLiteral("infoLine"))->trigger();
        QVERIFY(!window.statusBar()->isVisible());
        QVERIFY(!QSettings().value("ui/infoLine").toBool());
    }


    void infoLinePartsCanBeLeftOut()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        auto *facts = window.statusBar()->findChild<QLabel *>(QStringLiteral("fileInfo"));
        auto change = [&](const char *key, bool on) {
            QSettings().setValue(key, on);
            QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        };
        // Everything is on by default.
        QVERIFY(facts->text().contains("a.png") && facts->text().contains("20 × 20"));
        QVERIFY(status(window).contains("1 of 3") && status(window).contains("%"));
        change("ui/infoName", false);
        QVERIFY(!facts->text().contains("a.png"));
        QVERIFY(facts->text().contains("20 × 20"));
        change("ui/infoDimensions", false);
        QVERIFY(!facts->text().contains("20 × 20"));
        change("ui/infoFileSize", false);
        QVERIFY(facts->text().isEmpty());
        change("ui/infoZoom", false);
        QVERIFY(!status(window).contains("%"));
        change("ui/infoPosition", false);
        QVERIFY(!status(window).contains("1 of 3"));
        change("ui/infoName", true);
        QVERIFY(facts->text().contains("a.png")); // and back
        // The color under the pointer.
        auto *pixel = window.statusBar()->findChild<QLabel *>(QStringLiteral("pixel"));
        change("ui/infoPixel", false);
        QTest::mouseMove(view(window), view(window)->rect().center() - QPoint(3, 3));
        QTest::mouseMove(view(window), view(window)->rect().center());
        QTest::qWait(100);
        QVERIFY(!pixel->isVisible());
    }


    void fileListPicturesCanBeTurnedOff()
    {
        MainWindow window;
        window.resize(900, 700);
        window.show();
        openFolder(window);
        action(window, QStringLiteral("fileList"))->trigger();
        QListWidget *list = nullptr;
        auto find = [&] {
            for (auto *l : window.findChildren<QListWidget *>())
                if (!list || l->count() > list->count())
                    list = l;
            return list && list->count() == 3;
        };
        QTRY_VERIFY(find());
        auto pictures = [&] {
            int n = 0;
            for (int i = 0; i < list->count(); ++i)
                n += list->item(i)->data(Qt::UserRole + 1).toBool();
            return n;
        };
        QTRY_COMPARE(pictures(), 3); // on by default
        QSettings().setValue("ui/thumbnails", false);
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QTest::qWait(200);
        QCOMPARE(pictures(), 0);
        for (int i = 0; i < list->count(); ++i)
            QVERIFY(list->item(i)->icon().isNull());
        QSettings().setValue("ui/thumbnails", true);
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QTRY_COMPARE(pictures(), 3);
    }

    void colorsCopyInTheFormatsPeoplePaste()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        auto *pixel = window.statusBar()->findChild<QLabel *>(QStringLiteral("pixel"));
        QAction *copy = action(window, QStringLiteral("copyColor"));
        copy->trigger();
        QCOMPARE(window.findChild<Toast *>()->text(), QStringLiteral("Point at the image to pick a color"));
        emit view(window)->pixelHovered(QPoint(3, 4), QColor(0, 128, 0));
        QVERIFY2(pixel->text().contains(QStringLiteral("#008000   rgb(0, 128, 0)   hsl(120, 100%, 25%)")),
                 qPrintable(pixel->text()));
        // C copies hex; again, RGB, then HSL, then hex once more.
        const QStringList expected{"#008000", "rgb(0, 128, 0)", "hsl(120, 100%, 25%)", "#008000"};
        for (const QString &text : expected) {
            copy->trigger();
            QCOMPARE(QApplication::clipboard()->text(), text);
        }
        QVERIFY(window.findChild<Toast *>()->text().startsWith(QStringLiteral("Copied #008000")));
        // Another pixel starts again at hex.
        emit view(window)->pixelHovered(QPoint(5, 5), QColor(255, 0, 0, 128));
        copy->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("#ff000080"));
        action(window, QStringLiteral("copyColorRgb"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("rgba(255, 0, 0, 0.5)"));
        action(window, QStringLiteral("copyPixelPosition"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("5, 5"));
        // Off the image the pixel stays, so the readout can be clicked to copy.
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(view(window), &leave);
        QVERIFY(pixel->text().contains(QStringLiteral("x 5, y 5")));
        QTest::mouseClick(window.statusBar()->findChild<QWidget *>(QStringLiteral("pixelReadout")), Qt::LeftButton);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("#ff000080"));
        // The next image forgets it.
        action(window, QStringLiteral("next"))->trigger();
        QTRY_COMPARE(status(window).left(6), QStringLiteral("2 of 3"));
        QTRY_VERIFY(pixel->text().isEmpty());
    }

    // ------------------------------------------------------------ start screen

    void anEmptyWindowOffersWhatToOpen()
    {
        QSettings().setValue("recent", QStringList{m_dir.filePath("b.png"), m_dir.filePath("gone.png")});
        MainWindow window;
        window.show();
        auto *start = window.findChild<StartScreen *>();
        QVERIFY(start);
        QTRY_VERIFY(start->isVisible());
        QTRY_COMPARE(start->recentList()->count(), 1); // the missing one is left out; found off the GUI thread
        // Enter on a recent item opens it.
        start->recentList()->setFocus();
        start->recentList()->setCurrentRow(0);
        QTest::keyClick(start->recentList(), Qt::Key_Return);
        QTRY_VERIFY(view(window)->hasImage());
        QVERIFY(!start->isVisible());
        QCOMPARE(window.windowTitle(), QStringLiteral("b.png - Revelio"));
        // Errors are still shown as messages, not as the start screen.
        action(window, QStringLiteral("closeImage"))->trigger();
        QTRY_VERIFY(!view(window)->hasImage());
    }

    // ------------------------------------------------------------ palette

    void paletteRanksLikelyCommandsFirst()
    {
        QVERIFY(CommandPalette::score(QStringLiteral("rot"), QStringLiteral("Rotate Clockwise"))
                > CommandPalette::score(QStringLiteral("rot"), QStringLiteral("Previous Tab")));
        QVERIFY(CommandPalette::score(QStringLiteral("fs"), QStringLiteral("Full Screen"))
                > CommandPalette::score(QStringLiteral("fs"), QStringLiteral("Find Similar Images Slowly")) - 100);
        QCOMPARE(CommandPalette::score(QStringLiteral("xyz"), QStringLiteral("Rotate")), -1);
        QVERIFY(CommandPalette::score(QStringLiteral("copy path"), QStringLiteral("Copy File Path")) > 0);
    }

    void paletteRunsCommandsAndGoesToImages()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        action(window, QStringLiteral("commands"))->trigger();
        auto *palette = window.findChild<CommandPalette *>();
        QVERIFY(palette->isVisible());
        QCOMPARE(QApplication::focusWidget(), palette->field());
        // A number goes to that image.
        QTest::keyClicks(palette->field(), QStringLiteral("3"));
        QVERIFY(palette->list()->item(0)->text().startsWith(QStringLiteral("Go to image 3")));
        QTest::keyClick(palette->field(), Qt::Key_Return);
        QTRY_COMPARE(status(window).left(6), QStringLiteral("3 of 3"));
        QVERIFY(!palette->isRevealed());
        // A command by part of its name; it is then offered first.
        action(window, QStringLiteral("commands"))->trigger();
        QTest::keyClicks(palette->field(), QStringLiteral("first"));
        QTest::keyClick(palette->field(), Qt::Key_Return);
        QTRY_COMPARE(status(window).left(6), QStringLiteral("1 of 3"));
        action(window, QStringLiteral("commands"))->trigger();
        QCOMPARE(palette->list()->item(0)->text(), QStringLiteral("First"));
        // Esc closes it, and the keys belong to the image again.
        QTest::keyClick(palette->field(), Qt::Key_Escape);
        QVERIFY(!palette->isRevealed());
        QTest::keyClick(&window, Qt::Key_Right);
        QTRY_COMPARE(status(window).left(6), QStringLiteral("2 of 3"));
    }

    // ------------------------------------------------------------ keys

    void shortcutSheetShowsTheKeysInUse()
    {
        MainWindow window;
        window.show();
        action(window, QStringLiteral("random"))->setShortcut(QKeySequence(QStringLiteral("Ctrl+9")));
        action(window, QStringLiteral("shortcuts"))->trigger();
        auto *sheet = window.findChild<ShortcutSheet *>();
        QVERIFY(sheet->isVisible());
        QString random;
        QTreeWidget *tree = sheet->tree();
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            for (int i = 0; i < tree->topLevelItem(g)->childCount(); ++i) {
                QTreeWidgetItem *item = tree->topLevelItem(g)->child(i);
                if (item->text(0) == QStringLiteral("Random Image"))
                    random = item->text(1);
            }
        }
        QVERIFY2(random.contains(QStringLiteral("9")), qPrintable(random));
        QTest::keyClicks(sheet->field(), QStringLiteral("rotate"));
        int shown = 0;
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            for (int i = 0; i < tree->topLevelItem(g)->childCount(); ++i)
                shown += tree->topLevelItem(g)->child(i)->isHidden() ? 0 : 1;
        }
        QVERIFY(shown >= 2 && shown < 10);
        QTest::keyClick(sheet->field(), Qt::Key_Escape);
        QVERIFY(!sheet->isRevealed());
    }

    void f6VisitsThePanelsAndEscReturns()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        openFolder(window);
        action(window, QStringLiteral("information"))->trigger();
        auto *panel = window.findChild<QDockWidget *>(QStringLiteral("metadata"));
        QTRY_VERIFY(panel->isVisible());
        view(window)->setFocus();
        action(window, QStringLiteral("nextPane"))->trigger();
        QWidget *focus = QApplication::focusWidget();
        QVERIFY(focus && panel->isAncestorOf(focus));
        // In the panel the arrow keys move in its list, not through the images.
        QTest::keyClick(focus, Qt::Key_Down);
        QCOMPARE(status(window).left(6), QStringLiteral("1 of 3"));
        action(window, QStringLiteral("escape"))->trigger();
        QCOMPARE(QApplication::focusWidget(), view(window));
        action(window, QStringLiteral("previousPane"))->trigger();
        QVERIFY(panel->isAncestorOf(QApplication::focusWidget()));
    }

    void escapeClosesTheTopmostThingFirst()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        action(window, QStringLiteral("fullScreen"))->trigger();
        QTRY_VERIFY(window.isFullScreen());
        action(window, QStringLiteral("shortcuts"))->trigger();
        action(window, QStringLiteral("escape"))->trigger();
        QVERIFY(!window.findChild<ShortcutSheet *>()->isRevealed());
        QVERIFY(window.isFullScreen()); // one thing at a time
        action(window, QStringLiteral("escape"))->trigger();
        QTRY_VERIFY(!window.isFullScreen());
    }

    // ------------------------------------------------------------ menus

    void everyCommandIsInExactlyOneMenu()
    {
        MainWindow window;
        QHash<QAction *, int> found;
        std::function<void(QMenu *)> walk = [&](QMenu *menu) {
            const auto actions = menu->actions();
            for (QAction *action : actions) {
                if (action->menu())
                    walk(action->menu());
                else if (!action->isSeparator())
                    ++found[action];
            }
        };
        QStringList titles;
        for (QAction *top : window.menuBar()->actions()) {
            titles << top->text().remove('&');
            walk(top->menu());
        }
        QCOMPARE(titles, QStringList({"File", "Edit", "View", "Image", "Go", "Tools", "Window", "Help"}));
        // Every command that has a name, but Esc's (it closes whatever is on top).
        const auto actions = window.findChildren<QAction *>();
        QStringList missing, twice;
        for (QAction *action : actions) {
            const QString id = action->objectName();
            if (id.isEmpty() || id.startsWith(QLatin1String("_q_")) || id == QLatin1String("escape")
                || action->menu() || action->text().isEmpty())
                continue;
            if (action->property("defaults").isNull() && !id.contains(QLatin1Char('-'))
                && !QStringList{"recursive", "hiddenFiles", "wrap", "shuffle", "fileList"}.contains(id))
                continue; // not a command of the window (a widget's own action)
            const int count = found.value(action);
            if (count == 0)
                missing << id;
            else if (count > 1)
                twice << id;
        }
        QVERIFY2(missing.isEmpty(), qPrintable("not in a menu: " + missing.join(", ")));
        QVERIFY2(twice.isEmpty(), qPrintable("in two places: " + twice.join(", ")));
    }

    void rightClickOffersTheCommonCommands()
    {
        MainWindow window;
        window.resize(700, 500);
        window.show();
        openFolder(window);
        QStringList ids;
        bool shown = false;
        QTimer::singleShot(100, [&] {
            // Read while it is open: the menu is gone once it closes.
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                shown = true;
                for (QAction *action : menu->actions()) {
                    if (!action->isSeparator())
                        ids << action->objectName();
                }
                menu->close();
            }
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(50, 50), view(window)->mapToGlobal(QPoint(50, 50)));
        QApplication::sendEvent(&window, &event);
        QVERIFY(shown);
        QVERIFY2(ids.size() <= 14, qPrintable(ids.join(", ")));
        QVERIFY2(ids.contains("copyImage") && ids.contains("rotateRight") && ids.contains("commands"), qPrintable(ids.join(", ")));
    }

    // ------------------------------------------------------------ panels

    void informationIsReadOnlyForAnOpenPanel()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        auto *panel = window.findChild<QDockWidget *>(QStringLiteral("metadata"));
        auto *tree = panel->findChild<QTreeWidget *>();
        const auto shownName = [&] {
            return tree->topLevelItemCount() > 0 && tree->topLevelItem(0)->childCount() > 0
                       ? tree->topLevelItem(0)->child(0)->text(1)
                       : QString();
        };
        if (panel->isVisible()) // kept open from an earlier test
            action(window, QStringLiteral("information"))->trigger();
        QTRY_VERIFY(!panel->isVisible());
        action(window, QStringLiteral("next"))->trigger();
        QTRY_COMPARE(status(window).left(6), QStringLiteral("2 of 3"));
        QTRY_VERIFY(view(window)->path().endsWith(QStringLiteral("b.png")));
        QTest::qWait(100);
        QCOMPARE(tree->topLevelItemCount(), 0); // closed: nothing read
        // Opening the panel reads the picture on screen.
        action(window, QStringLiteral("information"))->trigger();
        QTRY_COMPARE(shownName(), QStringLiteral("b.png"));
        // Open, it follows each picture.
        action(window, QStringLiteral("next"))->trigger();
        QTRY_COMPARE(shownName(), QFileInfo(view(window)->path()).fileName());
        QVERIFY(shownName() != QStringLiteral("b.png"));
    }

    void informationComesInSections()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        action(window, QStringLiteral("information"))->trigger();
        auto *panel = window.findChild<QDockWidget *>(QStringLiteral("metadata"));
        auto *tree = panel->findChild<QTreeWidget *>();
        QTRY_VERIFY(tree->topLevelItemCount() >= 2);
        QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("File"));
        QCOMPARE(tree->topLevelItem(1)->text(0), QStringLiteral("Image"));
        for (int s = 0; s < tree->topLevelItemCount(); ++s) {
            QTreeWidgetItem *section = tree->topLevelItem(s);
            QVERIFY(!(section->flags() & Qt::ItemIsSelectable)); // titles are not values
            QCOMPARE(section->isExpanded(), section->text(0) != QStringLiteral("All Metadata"));
        }
        // Enter on a row copies it, and says what was copied.
        QTreeWidgetItem *size = nullptr;
        for (int i = 0; i < tree->topLevelItem(1)->childCount(); ++i) {
            if (tree->topLevelItem(1)->child(i)->text(0) == QStringLiteral("Dimensions"))
                size = tree->topLevelItem(1)->child(i);
        }
        QVERIFY(size);
        emit tree->itemActivated(size, 0);
        QCOMPARE(QApplication::clipboard()->text(), size->text(1));
        QCOMPARE(window.findChild<Toast *>()->text(), QStringLiteral("Copied Dimensions"));
    }

    void panelsShareOneHeader()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        for (const char *id : {"information", "histogram", "fileList"})
            action(window, QString::fromLatin1(id))->trigger();
        for (QDockWidget *dock : window.findChildren<QDockWidget *>()) {
            QVERIFY2(qobject_cast<PanelHeader *>(dock->titleBarWidget()), qPrintable(dock->objectName()));
        }
        auto *histogram = window.findChild<QDockWidget *>(QStringLiteral("histogram"));
        QTRY_VERIFY(histogram->isVisible());
        histogram->findChild<QToolButton *>(QStringLiteral("panelClose"))->click();
        QTRY_VERIFY(!histogram->isVisible());
        QVERIFY(!action(window, QStringLiteral("histogram"))->isChecked());
    }

    void fileListShowsThumbnailsAndAGrid()
    {
        MainWindow window;
        window.resize(900, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        openFolder(window);
        action(window, QStringLiteral("fileList"))->trigger();
        auto *dock = window.findChild<QDockWidget *>(QStringLiteral("filelist"));
        auto *list = dock->findChild<QListWidget *>();
        QTRY_COMPARE(list->count(), 3);
        QTRY_VERIFY(list->item(0)->data(Qt::UserRole + 1).toBool()); // its thumbnail came
        QCOMPARE(list->viewMode(), QListView::ListMode);
        // As a grid, from the panel's own button or Shift+B.
        dock->findChild<QToolButton *>(QStringLiteral("fileListLayout"))->click();
        QCOMPARE(list->viewMode(), QListView::IconMode);
        QVERIFY(QSettings().value("ui/fileListGrid").toBool());
        // In the grid the arrows move between cells, not through the images.
        list->setFocus();
        list->setCurrentRow(0);
        QTest::keyClick(list, Qt::Key_Right);
        QCOMPARE(list->currentRow(), 1);
        QCOMPARE(status(window).left(6), QStringLiteral("1 of 3"));
        action(window, QStringLiteral("fileListGrid"))->trigger();
        QCOMPARE(list->viewMode(), QListView::ListMode);
    }

    // ------------------------------------------------------------ preferences

    void preferencesAreFoundBySearch()
    {
        MainWindow window;
        const QList<QAction *> actions{action(window, QStringLiteral("next")), action(window, QStringLiteral("previous")),
                                       action(window, QStringLiteral("random"))};
        SettingsDialog dialog(actions);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
        auto *search = dialog.findChild<QLineEdit *>(QStringLiteral("preferencesSearch"));
        auto *categories = dialog.findChild<QListWidget *>(QStringLiteral("categories"));
        QCOMPARE(QApplication::focusWidget(), search);
        QStringList names;
        for (int i = 0; i < categories->count(); ++i)
            names << categories->item(i)->text();
        QCOMPARE(names, QStringList({"Appearance", "Viewing", "Slideshow", "Files", "Startup", "Performance", "Tools",
                                     "Keyboard"}));
        auto shown = [categories] {
            QStringList list;
            for (int i = 0; i < categories->count(); ++i) {
                if (!categories->item(i)->isHidden())
                    list << categories->item(i)->text();
            }
            return list;
        };
        // By a word of a setting, of its explanation, or of a command.
        QTest::keyClicks(search, QStringLiteral("preload"));
        QCOMPARE(shown(), QStringList({"Performance"}));
        QCOMPARE(categories->currentItem()->text(), QStringLiteral("Performance"));
        QVERIFY(dialog.findChild<QCheckBox *>(QStringLiteral("cache/preload"))->isVisible());
        QVERIFY(!dialog.findChild<QCheckBox *>(QStringLiteral("memory/power"))->isVisible());
        search->setText(QStringLiteral("random"));
        QCOMPARE(shown(), QStringList({"Slideshow", "Keyboard"}));
        auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("shortcutTable"));
        QVERIFY(table->isRowHidden(0) && !table->isRowHidden(2));
        // ↓ moves to the next category found; Esc clears before it closes.
        QTest::keyClick(search, Qt::Key_Down);
        QCOMPARE(categories->currentItem()->text(), QStringLiteral("Keyboard"));
        QTest::keyClick(search, Qt::Key_Escape);
        QVERIFY(search->text().isEmpty());
        QVERIFY(dialog.isVisible());
        QCOMPARE(shown().size(), 8);
        search->setText(QStringLiteral("zzzz"));
        QVERIFY(dialog.findChild<QLabel *>(QStringLiteral("noMatch"))->isVisible());
        // Enter goes into the page; the category is remembered for next time.
        search->setText(QStringLiteral("interval"));
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(dialog.isVisible()); // Enter did not accept the dialog
        QCOMPARE(QApplication::focusWidget(), dialog.findChild<QSpinBox *>(QStringLiteral("slideshow/interval")));
        QCOMPARE(QSettings().value("ui/preferencesPage").toInt(), 2);
    }

    void keyboardPageHasItsOwnSearch()
    {
        MainWindow window;
        const QList<QAction *> actions{action(window, QStringLiteral("next")), action(window, QStringLiteral("random")),
                                       action(window, QStringLiteral("previous"))};
        SettingsDialog dialog(actions);
        dialog.show();
        auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("shortcutTable"));
        auto *find = dialog.findChild<QLineEdit *>(QStringLiteral("shortcutSearch"));
        QVERIFY(table && find);
        QVERIFY(!find->accessibleName().isEmpty());
        auto hidden = [&] {
            QList<int> rows;
            for (int i = 0; i < table->rowCount(); ++i)
                if (table->isRowHidden(i))
                    rows << i;
            return rows;
        };
        QVERIFY(hidden().isEmpty());
        QList<int> others; // every row but Random, whatever the order
        for (int i = 0; i < table->rowCount(); ++i)
            if (!table->item(i, 0)->text().contains(QStringLiteral("Random")))
                others << i;
        QCOMPARE(others.size(), 2);
        find->setText(QStringLiteral("random")); // by name
        QCOMPARE(hidden(), others);
        find->setText(QStringLiteral("zzzz"));
        QCOMPARE(hidden().size(), 3);
        find->clear();
        QVERIFY(hidden().isEmpty());
        // By key: the one the first command has.
        const QString keys = qobject_cast<QKeySequenceEdit *>(table->cellWidget(0, 1))->keySequence()
                                 .toString(QKeySequence::NativeText);
        QVERIFY(!keys.isEmpty());
        find->setText(keys);
        QVERIFY(!table->isRowHidden(0));
        // The search over all pages and this one work together, and the page stays while typing.
        auto *all = dialog.findChild<QLineEdit *>(QStringLiteral("preferencesSearch"));
        find->setText(QStringLiteral("random"));
        all->setText(QStringLiteral("previous"));
        QCOMPARE(hidden().size(), 3); // no row matches both
        all->clear();
        QCOMPARE(hidden(), others);
    }

    void preferencesWarnOfKeyConflictsAsTheyHappen()
    {
        MainWindow window;
        const QList<QAction *> actions{action(window, QStringLiteral("next")), action(window, QStringLiteral("random"))};
        SettingsDialog dialog(actions);
        dialog.show();
        auto *note = dialog.findChild<QLabel *>(QStringLiteral("conflict"));
        QVERIFY(note->text().isEmpty());
        auto edits = dialog.findChildren<QKeySequenceEdit *>();
        QCOMPARE(edits.size(), 2);
        edits.at(1)->setKeySequence(QKeySequence(Qt::Key_Right)); // Random takes Next's key
        QVERIFY2(note->text().contains(QStringLiteral("Next")) && note->text().contains(QStringLiteral("Random")),
                 qPrintable(note->text()));
        dialog.findChild<QPushButton *>(QStringLiteral("resetKeys"))->click();
        QCOMPARE(edits.at(1)->keySequence(), QKeySequence(Qt::Key_X));
        QVERIFY(note->text().isEmpty());
    }

    // ------------------------------------------------------------ look

    void imagesFadeIntoEachOtherUnlessSavingPower()
    {
        MainWindow window;
        window.show();
        openFolder(window);
        QVERIFY(view(window)->transitions());
        action(window, QStringLiteral("next"))->trigger();
        QVERIFY(view(window)->hasImage()); // the last image stays until the next one is ready
        QTRY_COMPARE(status(window).left(6), QStringLiteral("2 of 3"));
        QSettings().setValue("memory/power", true);
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QVERIFY(!view(window)->transitions());
        action(window, QStringLiteral("next"))->trigger();
        QVERIFY(!view(window)->hasImage()); // freed before the next one loads
        QSettings().setValue("memory/power", false);
        QSettings().setValue("view/fade", false);
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QVERIFY(!view(window)->transitions());
    }

    void openingFromTheStartScreenDoesNotFlicker()
    {
        MainWindow window;
        window.show();
        auto *start = window.findChild<StartScreen *>();
        QTRY_VERIFY(start->isVisible());
        QVERIFY(!window.statusBar()->isVisibleTo(&window));
        // Watch the start screen from the moment of opening until the image is shown.
        bool startCameBack = false;
        QTimer watch;
        connect(&watch, &QTimer::timeout, &window, [&] { startCameBack |= start->isVisible(); });
        window.open({m_dir.filePath(QStringLiteral("b.png"))});
        QVERIFY(!start->isVisible());
        watch.start(2);
        QTRY_VERIFY(view(window)->hasImage());
        QTest::qWait(100);
        watch.stop();
        QVERIFY(!startCameBack);
        QVERIFY(window.statusBar()->isVisibleTo(&window));
    }

    void theThemeFollowsAChangeOfColors()
    {
        MainWindow window;
        const QPalette original = QApplication::palette();
        QPalette dark = original;
        dark.setColor(QPalette::Window, QColor(30, 30, 30));
        dark.setColor(QPalette::WindowText, QColor(230, 230, 230));
        QApplication::setPalette(dark);
        QTRY_VERIFY(qApp->styleSheet().contains(QStringLiteral("rgba(30, 30, 30, 255)")));
        QPalette light = original;
        light.setColor(QPalette::Window, QColor(240, 240, 240));
        light.setColor(QPalette::WindowText, QColor(20, 20, 20));
        QApplication::setPalette(light);
        QTRY_VERIFY(qApp->styleSheet().contains(QStringLiteral("rgba(240, 240, 240, 255)")));
        QVERIFY(!qApp->styleSheet().contains(QStringLiteral("rgba(30, 30, 30, 255)")));
        QApplication::setPalette(original);
    }

    // ------------------------------------------------------------ canvas marks

    void slowLoadsShowABusyLineQuickOnesNothing()
    {
        QWidget area;
        area.resize(400, 300);
        area.show();
        BusyLine line(&area);
        line.start();
        QVERIFY(!line.isVisible()); // a quick load ends before it shows
        line.stop();
        QTest::qWait(400);
        QVERIFY(!line.isVisible());
        line.start();
        QTRY_VERIFY(line.isVisible());
        QCOMPARE(line.width(), 400);
        line.stop();
        QVERIFY(!line.isVisible());
    }

    void draggedFilesShowWhereTheyLand()
    {
        MainWindow window;
        window.resize(700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *zone = window.findChild<DropZone *>();
        QVERIFY(zone && !zone->isVisible());
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(m_dir.filePath("a.png"))});
        QDragEnterEvent enter(QPoint(100, 100), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &enter);
        QVERIFY(zone->isVisible());
        QCOMPARE(zone->size(), view(window)->size());
        QDragLeaveEvent leave;
        QApplication::sendEvent(&window, &leave);
        QVERIFY(!zone->isVisible());
        // Dropped, it goes, and the image opens.
        QApplication::sendEvent(&window, &enter);
        QDropEvent drop(QPointF(100, 100), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &drop);
        QVERIFY(!zone->isVisible());
        QTRY_VERIFY(view(window)->hasImage());
    }

    void panelKeysFollowOnePattern()
    {
        MainWindow window;
        QCOMPARE(action(window, QStringLiteral("information"))->shortcut(), QKeySequence(Qt::Key_I));
        QCOMPARE(action(window, QStringLiteral("histogram"))->shortcut(), QKeySequence(Qt::Key_M));
        QVERIFY(action(window, QStringLiteral("fileList"))->shortcuts().contains(QKeySequence(Qt::Key_B)));
        QVERIFY(action(window, QStringLiteral("fileList"))->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_L)));
        QVERIFY(action(window, QStringLiteral("commands"))->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_K)));
    }

    // ------------------------------------------------------------ color vision

    // A red half and a green half, which a deutan confuses.
    QString redAndGreen(QTemporaryDir &dir)
    {
        QImage image(40, 20, QImage::Format_RGB32);
        for (int x = 0; x < 40; ++x) {
            for (int y = 0; y < 20; ++y)
                image.setPixel(x, y, x < 20 ? qRgb(200, 60, 40) : qRgb(70, 150, 50));
        }
        const QString path = dir.filePath("redgreen.png");
        image.save(path);
        return path;
    }

    void correctedColorsShowAndTheOriginalsAreRead()
    {
        QTemporaryDir dir;
        const QString path = redAndGreen(dir);
        QSettings settings;
        settings.setValue("colorVision/type", int(ColorVision::Type::Deutan));
        settings.setValue("colorVision/amount", 1.0);
        settings.setValue("colorVision/on", true);
        MainWindow window;
        window.show();
        window.open({path});
        ImageView *shown = view(window);
        QTRY_VERIFY(shown->hasImage());
        QTRY_VERIFY(!shown->displayImage().isNull());
        QVERIFY(shown->displayImage().pixel(5, 5) != shown->image().pixel(5, 5));
        QCOMPARE(shown->image().pixelColor(5, 5), QColor(200, 60, 40)); // the file's own
        QVERIFY(action(window, QStringLiteral("correctColors"))->isChecked());
        // The readout and Copy Color describe the original color, by name too.
        emit shown->pixelHovered(QPoint(5, 5), shown->image().pixelColor(5, 5));
        auto *label = window.statusBar()->findChild<QLabel *>("pixel");
        QVERIFY2(label->text().contains("#c83c28") && label->text().contains("≈ red"), qPrintable(label->text()));
        action(window, QStringLiteral("copyColor"))->trigger();
        QTRY_COMPARE(QApplication::clipboard()->text(), QStringLiteral("#c83c28"));
        QVERIFY(window.findChild<Toast *>()->text().contains("(red)"));
    }

    void correctionTurnsOffAndOnWithoutDecodingAgain()
    {
        QTemporaryDir dir;
        const QString path = redAndGreen(dir);
        QSettings settings;
        settings.setValue("colorVision/type", int(ColorVision::Type::Protan));
        settings.setValue("colorVision/on", true);
        MainWindow window;
        window.show();
        window.open({path});
        ImageView *shown = view(window);
        QTRY_VERIFY(!shown->displayImage().isNull());
        const qint64 decoded = shown->image().cacheKey();
        action(window, QStringLiteral("correctColors"))->trigger();
        QTRY_VERIFY(shown->displayImage().isNull());
        QVERIFY(!settings.value("colorVision/on").toBool());
        action(window, QStringLiteral("correctColors"))->trigger();
        QTRY_VERIFY(!shown->displayImage().isNull());
        QCOMPARE(shown->image().cacheKey(), decoded); // the same pixels, made again for display only
    }

    void highlightKeepsOnlyTheHueUnderThePointer()
    {
        QTemporaryDir dir;
        const QString path = redAndGreen(dir);
        MainWindow window;
        window.show();
        window.open({path});
        ImageView *shown = view(window);
        QTRY_VERIFY(shown->hasImage());
        QVERIFY(shown->displayImage().isNull());
        emit shown->pixelHovered(QPoint(5, 5), shown->image().pixelColor(5, 5));
        action(window, QStringLiteral("highlightHue"))->trigger();
        QTRY_VERIFY(!shown->displayImage().isNull());
        QCOMPARE(shown->displayImage().pixelColor(5, 5), QColor(200, 60, 40)); // red stays
        const QColor green = shown->displayImage().pixelColor(30, 5);
        QVERIFY(green.red() == green.green() && green.green() == green.blue()); // green goes gray
        QTRY_VERIFY(status(window).contains("only red"));
        action(window, QStringLiteral("highlightHue"))->trigger();
        QTRY_VERIFY(shown->displayImage().isNull());
        QVERIFY(!status(window).contains("only red"));
    }

    void tuningFindsTheCorrectionChosen()
    {
        ColorVisionDialog dialog(QImage(60, 40, QImage::Format_RGB32));
        dialog.show();
        dialog.findChild<QPushButton *>("start")->click();
        dialog.findChild<QToolButton *>("type2")->click(); // the deutan panel
        dialog.findChild<QToolButton *>("strength2")->click(); // 75%
        QCOMPARE(dialog.type(), ColorVision::Type::Deutan);
        QCOMPARE(dialog.amount(), 0.75);
        auto *slider = dialog.findChild<QSlider *>("strength");
        QCOMPARE(slider->value(), 75);
        slider->setValue(60); // fine tuning
        QCOMPARE(dialog.amount(), 0.6);
        dialog.findChild<QPushButton *>("save")->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));

        ColorVisionDialog normal{QImage()};
        normal.show();
        normal.findChild<QPushButton *>("start")->click();
        normal.findChild<QPushButton *>("allSame")->click();
        QCOMPARE(normal.type(), ColorVision::Type::None);
        QVERIFY(normal.findChild<QLabel *>("summary")->text().contains("No correction needed"));
    }

    void aTypeCanBeChosenWithoutTheTest()
    {
        ColorVisionDialog dialog{QImage()};
        dialog.show();
        dialog.findChild<QPushButton *>("direct")->click();
        dialog.findChild<QPushButton *>("direct2")->click(); // green-weak
        QCOMPARE(dialog.type(), ColorVision::Type::Deutan);
        QCOMPARE(dialog.amount(), 0.75);
        QVERIFY(dialog.findChild<QLabel *>("summary")->text().contains("green-weak"));
        dialog.findChild<QPushButton *>("save")->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
    }

    void simulationAndPatternsAreInTheColorVisionMenu()
    {
        MainWindow window;
        window.resize(900, 700);
        window.show();
        openFolder(window);
        QVERIFY(ColorVision::display().seenAs.isIdentity());
        action(window, QStringLiteral("simulate1"))->trigger(); // red-weak
        QVERIFY(!ColorVision::display().seenAs.isIdentity());
        QVERIFY(action(window, QStringLiteral("simulate1"))->isChecked());
        QTRY_VERIFY(status(window).contains("simulating"));
        QVERIFY(!action(window, QStringLiteral("correctColors"))->isChecked()); // not a correction
        action(window, QStringLiteral("simulate0"))->trigger();
        QVERIFY(ColorVision::display().seenAs.isIdentity());
        QTRY_VERIFY(!status(window).contains("simulating"));
        action(window, QStringLiteral("colorPatterns"))->trigger();
        QVERIFY(ColorVision::display().patterns);
        QVERIFY(QSettings().value("colorVision/patterns").toBool());
        action(window, QStringLiteral("colorPatterns"))->trigger();
        QVERIFY(!ColorVision::display().patterns);
        QSettings().remove("colorVision/patterns");
    }

    void fileListPicturesFollowTheCorrectionIfAsked()
    {
        QTemporaryDir dir;
        QImage image(48, 48, QImage::Format_RGB32);
        image.fill(qRgb(200, 60, 40));
        for (const char *name : {"a.png", "b.png"})
            QVERIFY(image.save(dir.filePath(QString::fromLatin1(name))));
        MainWindow window;
        window.resize(900, 700);
        window.show();
        window.open({dir.filePath("a.png")});
        action(window, QStringLiteral("fileList"))->trigger();
        QListWidget *list = nullptr;
        auto find = [&] {
            for (auto *l : window.findChildren<QListWidget *>())
                if (!list || l->count() > list->count())
                    list = l;
            return list && list->count() == 2;
        };
        QTRY_VERIFY(find());
        auto firstColor = [&] {
            const QImage icon = list->item(1)->icon().pixmap(48).toImage();
            return icon.isNull() ? QRgb(0) : icon.pixel(icon.width() / 2, icon.height() / 2);
        };
        QTRY_VERIFY(list->item(1)->data(Qt::UserRole + 1).toBool());
        const QRgb plain = firstColor();
        action(window, QStringLiteral("simulate1"))->trigger();
        QTest::qWait(500);
        QCOMPARE(firstColor(), plain); // off by default: the pictures stay as they are
        QSettings().setValue("colorVision/thumbnails", true);
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QTRY_VERIFY(firstColor() != plain);
        QSettings().setValue("colorVision/thumbnails", false);
        QMetaObject::invokeMethod(&window, "applySettings", Qt::DirectConnection);
        QTRY_COMPARE(firstColor(), plain);
        action(window, QStringLiteral("simulate0"))->trigger();
        QSettings().remove("colorVision/thumbnails");
    }

    void zoomingInKeepsTheColorsCorrected()
    {
        QTemporaryDir dir;
        QImage big(2400, 1600, QImage::Format_RGB32);
        big.fill(QColor(200, 60, 40));
        QVERIFY(big.save(dir.filePath("big.png")));
        QSettings settings;
        settings.setValue("colorVision/type", int(ColorVision::Type::Deutan));
        settings.setValue("colorVision/on", true);
        MainWindow window;
        window.resize(700, 500);
        window.show();
        window.open({dir.filePath("big.png")});
        ImageView *shown = view(window);
        QTRY_VERIFY(!shown->displayImage().isNull());
        QVERIFY(shown->image().width() < 2400);
        action(window, QStringLiteral("actualSize"))->trigger();
        QTRY_COMPARE(shown->image().width(), 2400); // the sharper decode
        QTRY_COMPARE(shown->displayImage().size(), shown->image().size());
    }

    void pastedImagesAreCorrectedToo()
    {
        QSettings settings;
        settings.setValue("colorVision/type", int(ColorVision::Type::Protan));
        settings.setValue("colorVision/on", true);
        MainWindow window;
        window.show();
        QImage image(30, 20, QImage::Format_RGB32);
        image.fill(QColor(200, 60, 40));
        QApplication::clipboard()->setImage(image);
        action(window, QStringLiteral("paste"))->trigger();
        QTRY_VERIFY(view(window)->hasImage());
        QVERIFY(!view(window)->displayImage().isNull());
    }

    void tuningNamesTheKeyInUse()
    {
        ColorVisionDialog dialog(QImage(), QStringLiteral("K"));
        dialog.show();
        dialog.findChild<QPushButton *>("start")->click();
        dialog.findChild<QToolButton *>("type1")->click();
        dialog.findChild<QToolButton *>("strength0")->click();
        QVERIFY(dialog.findChild<QLabel *>("summary")->text().contains("Press K"));
    }

    void vectorPicturesAreCorrectedToo()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("red.svg"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>"
                   "<rect width='100' height='100' fill='#c83c28'/></svg>");
        file.close();
        ImageView shown;
        shown.resize(200, 200);
        shown.setImage(ImageLoader::decode(file.fileName()));
        const auto centre = [&shown] { return shown.grab().toImage().pixelColor(100, 100); };
        QCOMPARE(centre(), QColor(0xc8, 0x3c, 0x28));
        ColorVision::setDisplay({ColorVision::correction(ColorVision::Type::Deutan, 1.0), ColorVision::Hue::None});
        QVERIFY(centre() != QColor(0xc8, 0x3c, 0x28));
        ColorVision::setDisplay({});
        QCOMPARE(centre(), QColor(0xc8, 0x3c, 0x28));
    }

    void animationFramesAreCorrectedToo()
    {
        ColorVision::setDisplay({ColorVision::correction(ColorVision::Type::Deutan, 1.0), ColorVision::Hue::None});
        ImageView shown;
        shown.resize(200, 200);
        shown.show();
        shown.setImage(ImageLoader::decode(QStringLiteral(TEST_DATA_DIR "/anim.gif")));
        QVERIFY(shown.isAnimated());
        QTRY_VERIFY(shown.frameIndex() > 0); // a frame from the animation itself
        QTRY_VERIFY(!shown.displayImage().isNull());
        QCOMPARE(shown.displayImage().size(), shown.image().size());
        ColorVision::setDisplay({});
    }
};

QTEST_MAIN(UiTest)
#include "tst_ui.moc"
