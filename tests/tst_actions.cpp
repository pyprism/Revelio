// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "dialogs.h"
#include "fileops.h"
#include "imageview.h"
#include "mainwindow.h"
#include "metadata.h"

#include <QAction>
#include <QClipboard>
#include <QDateTime>
#include <QDockWidget>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QNativeGestureEvent>
#include <QPointingDevice>
#include <QWheelEvent>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <QTreeWidget>

class ActionTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;
    QTemporaryDir m_dir;
    std::unique_ptr<MainWindow> m_window;

    static QImage solid(int width, int height, const QColor &color)
    {
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(color);
        return image;
    }

    QString status() const
    {
        return m_window->statusBar()->findChild<QLabel *>(QStringLiteral("status"))->text();
    }
    ImageView *view() const { return m_window->findChild<ImageView *>(); }
    QString name() const { return m_window->windowTitle().section(' ', 0, 0); }

    void trigger(const char *id)
    {
        QAction *action = m_window->findChild<QAction *>(QLatin1String(id));
        QVERIFY2(action, id);
        action->trigger();
    }

    void triggerText(const QString &text)
    {
        const auto actions = m_window->findChildren<QAction *>();
        for (QAction *action : actions) {
            if (action->text() == text)
                return action->trigger();
        }
        const auto menus = m_window->findChildren<QMenu *>();
        for (QMenu *menu : menus) {
            for (QAction *action : menu->actions()) {
                if (action->text() == text)
                    return action->trigger();
            }
        }
        QFAIL(qPrintable("No action " + text));
    }

    // Runs `handle` on the next dialog of the given type.
    template <typename Dialog, typename Handler>
    void answer(Handler handle)
    {
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [timer, handle] {
            const auto widgets = QApplication::topLevelWidgets();
            for (QWidget *widget : widgets) {
                auto *dialog = qobject_cast<Dialog *>(widget);
                if (dialog && dialog->isVisible()) {
                    timer->deleteLater();
                    timer->stop();
                    handle(dialog);
                    return;
                }
            }
        });
        timer->start(20);
    }

    void openFolder()
    {
        m_window->open({m_dir.path()});
        QTRY_COMPARE(name(), QStringLiteral("a.png"));
        QTRY_VERIFY(view()->hasImage());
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

        // Red top-left quadrant on blue, so every rotation and flip differs.
        QImage corner = solid(100, 100, Qt::blue);
        for (int y = 0; y < 50; ++y)
            for (int x = 0; x < 50; ++x)
                corner.setPixelColor(x, y, Qt::red);
        QVERIFY(corner.save(m_dir.filePath("a.png")));
        QVERIFY(solid(10, 10, Qt::green).save(m_dir.filePath("b.png")));
        QVERIFY(solid(10, 10, Qt::green).save(m_dir.filePath("c.png")));
        QVERIFY(solid(10, 10, Qt::green).save(m_dir.filePath(".hidden.png")));
#ifdef Q_OS_WIN
        // A leading dot hides nothing on Windows; the attribute does.
        SetFileAttributesW(reinterpret_cast<LPCWSTR>(m_dir.filePath(".hidden.png").utf16()), FILE_ATTRIBUTE_HIDDEN);
#endif
        // b is the oldest, then c, then a.
        const QDateTime now = QDateTime::currentDateTime();
        const std::pair<const char *, int> ages[] = {{"a.png", 1}, {"b.png", 30}, {"c.png", 20}};
        for (const auto &[file, days] : ages) {
            QFile handle(m_dir.filePath(file));
            QVERIFY(handle.open(QIODevice::ReadWrite));
            QVERIFY(handle.setFileTime(now.addDays(-days), QFileDevice::FileModificationTime));
        }
    }

    void init()
    {
        QSettings().clear();
        QSettings().setValue("slideshow/fullScreen", false);
        m_window = std::make_unique<MainWindow>();
        m_window->resize(600, 500);
        m_window->show();
        m_window->activateWindow();
    }

    void cleanup() { m_window.reset(); }

    void transformsEachQuadrant()
    {
        openFolder();
        // Which quadrant of the widget is red: 0 top-left, then clockwise.
        auto redAt = [this] {
            const QImage shot = view()->grab().toImage();
            const qreal dpr = view()->devicePixelRatioF();
            const QPoint center(view()->width() / 2, view()->height() / 2);
            const int off = int(20 / dpr);
            const QPoint offsets[] = {{-off, -off}, {off, -off}, {off, off}, {-off, off}};
            for (int i = 0; i < 4; ++i) {
                if (shot.pixelColor((center + offsets[i]) * dpr) == QColor(Qt::red))
                    return i;
            }
            return -1;
        };
        QCOMPARE(redAt(), 0);
        trigger("rotateLeft");
        QCOMPARE(redAt(), 3);
        trigger("resetTransform");
        trigger("rotateHalf");
        QCOMPARE(redAt(), 2);
        trigger("resetTransform");
        trigger("flipH");
        QCOMPARE(redAt(), 1);
        trigger("resetTransform");
        trigger("actualSize");
        QCOMPARE(view()->zoom(), 1.0);
    }

    void copiesTextAndFile()
    {
        openFolder();
        trigger("copyPath");
        QCOMPARE(QApplication::clipboard()->text(),
                 QDir::toNativeSeparators(m_dir.filePath("a.png")));
        trigger("copyName");
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("a.png"));
        trigger("copyFile"); // whether the file says where it was taken is read off the GUI thread
        QTRY_COMPARE(QApplication::clipboard()->mimeData()->urls(),
                     QList<QUrl>{QUrl::fromLocalFile(m_dir.filePath("a.png"))});
    }

    void inspectsPixels()
    {
        openFolder();
        const QPointF at = view()->imageTransform().map(QPointF(10.5, 20.5));
        QMouseEvent move(QEvent::MouseMove, at, view()->mapToGlobal(at), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view(), &move);
        bool shown = false;
        const auto labels = m_window->statusBar()->findChildren<QLabel *>();
        for (QLabel *label : labels)
            shown |= label->text().startsWith("x 10, y 20   #ff0000   rgb(255, 0, 0)");
        QVERIFY(shown);
        trigger("copyColor");
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("#ff0000"));
    }

    void pastesImage()
    {
        QApplication::clipboard()->setImage(solid(7, 5, Qt::yellow));
        trigger("paste");
        QCOMPARE(view()->imageSize(), QSize(7, 5));
        QCOMPARE(m_window->windowTitle(), QStringLiteral("Clipboard - Revelio"));
    }

    void sortsByDateAndReverses()
    {
        openFolder();
        m_window->setSort(SortKey::Modified);
        QTRY_COMPARE(status().section(' ', 0, 2), QStringLiteral("3 of 3")); // a is newest
        trigger("first");
        QCOMPARE(name(), QStringLiteral("b.png"));
        triggerText("Descending");
        QTRY_COMPARE(status().section(' ', 0, 2), QStringLiteral("3 of 3"));
        trigger("first");
        QCOMPARE(name(), QStringLiteral("a.png"));
    }

    void jumpsRandomizesAndFilters()
    {
        openFolder();
        answer<QInputDialog>([](QInputDialog *dialog) {
            dialog->setIntValue(3);
            dialog->accept();
        });
        trigger("jump");
        QCOMPARE(name(), QStringLiteral("c.png"));
        trigger("random");
        QVERIFY(name() != QStringLiteral("c.png"));
        answer<QInputDialog>([](QInputDialog *dialog) {
            dialog->setTextValue("b");
            dialog->accept();
        });
        trigger("filter");
        QTRY_COMPARE(status().section(' ', 0, 2), QStringLiteral("1 of 1"));
    }

    void showsHiddenFilesAndRecent()
    {
        openFolder();
        triggerText("Show &Hidden Files");
        QTRY_VERIFY(status().contains("of 4"));
        triggerText("Show &Hidden Files");
        QTRY_VERIFY(status().contains("of 3"));
        QCOMPARE(QSettings().value("recent").toStringList().first(), m_dir.path());
    }

    void goesToParentFolder()
    {
        QTemporaryDir root;
        QVERIFY(QDir(root.path()).mkdir("inner"));
        QVERIFY(solid(4, 4, Qt::red).save(root.filePath("outer.png")));
        QVERIFY(solid(4, 4, Qt::red).save(root.filePath("inner/in.png")));
        m_window->open({root.filePath("inner")});
        QTRY_COMPARE(name(), QStringLiteral("in.png"));
        trigger("parent");
        QTRY_COMPARE(name(), QStringLiteral("outer.png"));
    }

    void mouseButtonsNavigateAndDoubleClickToggles()
    {
        openFolder();
        QTest::mouseClick(m_window.get(), Qt::ForwardButton);
        QCOMPARE(name(), QStringLiteral("b.png"));
        QTest::mouseClick(m_window.get(), Qt::BackButton);
        QCOMPARE(name(), QStringLiteral("a.png"));
        QTest::mouseDClick(view(), Qt::LeftButton);
        QTRY_VERIFY(m_window->isFullScreen());
        QVERIFY(!m_window->statusBar()->isVisible());
        trigger("escape");
        QTRY_VERIFY(!m_window->isFullScreen());
    }

    void paintsBackgrounds()
    {
        LoadResult clear;
        clear.image = QImage(100, 100, QImage::Format_ARGB32_Premultiplied);
        clear.image.fill(Qt::transparent);
        ImageView widget;
        widget.resize(300, 300);
        widget.setImage(clear);
        widget.setBackground(ImageView::Background::Custom, QColor(10, 20, 30));
        QCOMPARE(widget.grab().toImage().pixelColor(2, 2), QColor(10, 20, 30));
        widget.setBackground(ImageView::Background::Checkerboard);
        const QImage shot = widget.grab().toImage();
        const QColor center = shot.pixelColor(shot.width() / 2, shot.height() / 2);
        QVERIFY(center == QColor(0xcc, 0xcc, 0xcc) || center == QColor(0x99, 0x99, 0x99));
    }

    void drawsPixelGridAtHighZoom()
    {
        LoadResult result;
        result.image = solid(100, 100, Qt::white); // covers the widget at both zooms
        ImageView widget;
        widget.resize(300, 300);
        widget.setImage(result);
        auto colors = [&widget] {
            const QImage shot = widget.grab().toImage();
            QSet<QRgb> seen;
            for (int x = shot.width() / 2 - 60; x < shot.width() / 2 + 60; ++x)
                seen.insert(shot.pixel(x, shot.height() / 2 + 7));
            return seen.size();
        };
        widget.setZoomPercent(800);
        QCOMPARE(colors(), 1);
        widget.setZoomPercent(3200);
        QVERIFY(colors() > 1);
    }

    void describesAspectAndAccessibility()
    {
        LoadResult result;
        result.path = m_dir.filePath("a.png");
        result.image = solid(160, 90, Qt::red);
        QVERIFY(readMetadata(result).contains({"Aspect ratio", "16:9"}));
        QCOMPARE(view()->accessibleName(), QStringLiteral("Image"));
    }

    void zoomsInWholeSteps()
    {
        openFolder();
        trigger("integerZoom");
        trigger("actualSize");
        trigger("zoomIn");
        QCOMPARE(view()->zoom(), 2.0);
        trigger("zoomIn");
        QCOMPARE(view()->zoom(), 3.0);
        trigger("zoomOut");
        trigger("zoomOut");
        trigger("zoomOut");
        QCOMPARE(view()->zoom(), 0.5);
    }

    void pansWithKeyboard()
    {
        openFolder();
        m_window->setZoomPercent(3200);
        const QPointF before = view()->imageTransform().map(QPointF(0, 0));
        QTest::keyClick(m_window.get(), Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(view()->imageTransform().map(QPointF(0, 0)) - before, QPointF(-80, 0));
        QCOMPARE(name(), QStringLiteral("a.png"));
    }

    void createsFolderAndRunsFoundCommand()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("x.png")));
        m_window->open({dir.path()});
        QTRY_VERIFY(view()->hasImage());
        answer<QInputDialog>([](QInputDialog *dialog) {
            dialog->setTextValue("made");
            dialog->accept();
        });
        trigger("newFolder");
        QVERIFY(QFileInfo(dir.filePath("made")).isDir());
        // The command palette: type part of the name, Enter runs it.
        trigger("commands");
        auto *field = m_window->findChild<QLineEdit *>(QStringLiteral("paletteField"));
        QVERIFY(field && field->isVisible());
        QTest::keyClicks(field, "copy file name");
        QTest::keyClick(field, Qt::Key_Return);
        QTRY_COMPARE(QApplication::clipboard()->text(), QStringLiteral("x.png"));
    }

    void readsGpsPositionAndHasTooltips()
    {
#ifdef REVELIO_HAVE_EXIV2
        const auto position = gpsPosition(QStringLiteral(TEST_DATA_DIR "/exif.jpg"));
        QVERIFY(position.has_value());
        QVERIFY(qAbs(position->first - 23.7) < 0.001);
        QVERIFY(qAbs(position->second - 90.4) < 0.001);
#endif
        QVERIFY(!gpsPosition(m_dir.filePath("a.png")).has_value());
        const auto buttons = m_window->findChild<QWidget *>(QStringLiteral("controls"))->findChildren<QToolButton *>();
        QVERIFY(!buttons.isEmpty());
        for (QToolButton *button : buttons)
            QVERIFY2(!button->toolTip().isEmpty() && !button->toolTip().contains('&'), qPrintable(button->objectName()));
    }

    void zoomsByPinchAndWheel()
    {
        openFolder();
        trigger("actualSize");
        const QPointF at(view()->width() / 2.0, view()->height() / 2.0);
        auto gesture = [this, at](Qt::NativeGestureType type, qreal value) {
            QNativeGestureEvent event(type, QPointingDevice::primaryPointingDevice(), 2, at, at,
                                      view()->mapToGlobal(at), value, QPointF());
            QCoreApplication::sendEvent(view(), &event);
        };
        gesture(Qt::ZoomNativeGesture, 0.5);
        QCOMPARE(view()->zoom(), 1.5);
        gesture(Qt::SmartZoomNativeGesture, 0);
        QCOMPARE(view()->fitMode(), ImageView::Fit::Window);

        const double before = view()->zoom();
        QWheelEvent wheel(at, view()->mapToGlobal(at), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view(), &wheel);
        QCOMPARE(view()->zoom(), before * 1.25);
    }

    void searchesMetadata()
    {
        openFolder();
        trigger("information");
        auto *panel = m_window->findChild<QDockWidget *>(QStringLiteral("metadata"));
        auto *tree = panel->findChild<QTreeWidget *>();
        // Rows grouped in sections: File first.
        QTRY_VERIFY(tree->topLevelItemCount() >= 2);
        QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("File"));
        auto *name = tree->topLevelItem(0)->child(0);
        panel->findChild<QLineEdit *>()->setText("Dimensions");
        int visible = 0;
        for (int s = 0; s < tree->topLevelItemCount(); ++s) {
            for (int i = 0; i < tree->topLevelItem(s)->childCount(); ++i)
                visible += !tree->topLevelItem(s)->child(i)->isHidden();
        }
        QCOMPARE(visible, 1);
        QVERIFY(tree->topLevelItem(0)->isHidden()); // a section with nothing found goes
        emit tree->itemDoubleClicked(name, 1);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("a.png"));
    }

    void slideshowStopsAtEndAndShowsName()
    {
        QSettings().setValue("slideshow/loop", false);
        QSettings().setValue("slideshow/name", true);
        openFolder();
        trigger("last");
        QTRY_VERIFY(view()->hasImage());
        m_window->startSlideshow(std::chrono::seconds(1));
        QVERIFY(m_window->inSlideshow());
        QTRY_VERIFY_WITH_TIMEOUT(!m_window->inSlideshow(), 3000);
        QCOMPARE(name(), QStringLiteral("c.png"));
    }

    void confirmsAndRenames()
    {
        QTemporaryDir dir;
        QVERIFY(solid(4, 4, Qt::red).save(dir.filePath("old.png")));
        m_window->open({dir.filePath("old.png")});
        QTRY_VERIFY(view()->hasImage());
        answer<QInputDialog>([](QInputDialog *dialog) {
            dialog->setTextValue("new.png");
            dialog->accept();
        });
        trigger("rename");
        QTRY_VERIFY(QFile::exists(dir.filePath("new.png")));
        QTRY_COMPARE(name(), QStringLiteral("new.png"));
        QTRY_VERIFY(view()->hasImage());
        // The old picture stays until the renamed file is shown; a file operation waits for it.
        QTRY_COMPARE(QFileInfo(view()->path()).fileName(), QStringLiteral("new.png"));
        // Answering No keeps the file.
        answer<QMessageBox>([](QMessageBox *box) { box->button(QMessageBox::No)->click(); });
        trigger("delete");
        QVERIFY(QFile::exists(dir.filePath("new.png")));
        answer<QMessageBox>([](QMessageBox *box) { box->button(QMessageBox::Yes)->click(); });
        trigger("delete");
        QTRY_VERIFY(!QFile::exists(dir.filePath("new.png")));
        QTRY_VERIFY(!view()->hasImage());
    }

    void preservesTimestampOnCopy()
    {
        QTemporaryDir other;
        QString copy;
        QCOMPARE(FileOps::copyTo(m_dir.filePath("b.png"), other.path(), &copy), QString());
        QCOMPARE(QFileInfo(copy).lastModified().toSecsSinceEpoch(),
                 QFileInfo(m_dir.filePath("b.png")).lastModified().toSecsSinceEpoch());
    }

    void printsToPdf()
    {
        QTemporaryDir dir;
        const QString pdf = dir.filePath("page.pdf");
        QVERIFY(FileOps::printToPdf(solid(40, 20, Qt::red), pdf));
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.read(5) == "%PDF-");
        QVERIFY(file.size() > 500);
    }
};

QTEST_MAIN(ActionTest)
#include "tst_actions.moc"
