// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageview.h"
#include "mainwindow.h"

#include <QAction>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <QFileOpenEvent>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QUrl>

class MainWindowTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QTemporaryDir m_settings;

    static QString status(const MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>(QStringLiteral("status"))->text();
    }

    static void trigger(const MainWindow &window, const QString &text)
    {
        const auto actions = window.findChildren<QAction *>();
        for (QAction *action : actions) {
            if (action->text() == text) {
                action->trigger();
                return;
            }
        }
        QFAIL(qPrintable("No action " + text));
    }

private slots:
    void initTestCase()
    {
        // Keep test settings away from the user's real settings.
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        QSettings().clear();

        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(Qt::green);
        for (const char *name : {"a1.png", "a2.png", "a10.png"})
            QVERIFY(image.save(m_dir.filePath(name)));
    }

    void cleanupTestCase()
    {
        QSettings().clear();
    }

    void opensFolderAndWraps()
    {
        MainWindow window;
        window.show();
        window.open({m_dir.path()});
        QTRY_COMPARE(status(window), QStringLiteral("1 of 3   100%"));
        trigger(window, "&Previous");
        QTRY_COMPARE(status(window), QStringLiteral("3 of 3   100%"));
        QCOMPARE(window.windowTitle(), QStringLiteral("a10.png - Revelio"));
        trigger(window, "&Next");
        QTRY_COMPARE(status(window), QStringLiteral("1 of 3   100%"));
    }

    void singleFileBrowsesItsFolder()
    {
        MainWindow window;
        window.open({m_dir.filePath("a2.png")});
        QTRY_COMPARE(status(window), QStringLiteral("2 of 3   100%"));
    }

    void handlesFileOpenEvent()
    {
        MainWindow window;
        QFileOpenEvent event(m_dir.filePath("a10.png"));
        QCoreApplication::sendEvent(qApp, &event);
        QTRY_COMPARE(status(window), QStringLiteral("3 of 3   100%"));
    }

    void handlesDrop()
    {
        MainWindow window;
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(m_dir.filePath("a1.png")),
                      QUrl::fromLocalFile(m_dir.filePath("a2.png"))});
        window.show();
        // A widget only receives a drop after it has accepted the drag.
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton,
                              Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent event(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &event);
        QTRY_COMPARE(status(window), QStringLiteral("1 of 2   100%"));
    }

    void fullScreenHidesChrome()
    {
        MainWindow window;
        window.show();
        QVERIFY(!window.statusBar()->isVisibleTo(&window)); // the start screen has no info line
        window.open({m_dir.path()});
        QTRY_VERIFY(window.statusBar()->isVisibleTo(&window));
        trigger(window, "F&ull Screen");
        QTRY_VERIFY(!window.menuBar()->isVisibleTo(&window));
        QVERIFY(!window.statusBar()->isVisibleTo(&window));
        trigger(window, "Leave Slideshow or Full Screen");
        QTRY_VERIFY(window.menuBar()->isVisibleTo(&window));
        QVERIFY(window.statusBar()->isVisibleTo(&window));
    }

    void navigatesWithKeys()
    {
        MainWindow window;
        window.show();
        window.activateWindow();
        window.open({m_dir.path()});
        QTRY_COMPARE(status(window), QStringLiteral("1 of 3   100%"));
        QTest::keyClick(&window, Qt::Key_End);
        QTRY_COMPARE(status(window), QStringLiteral("3 of 3   100%"));
        QTest::keyClick(&window, Qt::Key_Home);
        QTRY_COMPARE(status(window), QStringLiteral("1 of 3   100%"));
        QTest::keyClick(&window, Qt::Key_Right);
        QTRY_COMPARE(status(window), QStringLiteral("2 of 3   100%"));
        QTest::keyClick(&window, Qt::Key_Left);
        QTRY_COMPARE(status(window), QStringLiteral("1 of 3   100%"));
    }

    void aboutShowsLicenseAndCredit()
    {
        MainWindow window;
        // The About box is modal on some platforms and not on macOS.
        QString text;
        QTimer poll;
        connect(&poll, &QTimer::timeout, this, [&text] {
            const auto widgets = QApplication::topLevelWidgets();
            for (QWidget *widget : widgets) {
                auto *box = qobject_cast<QMessageBox *>(widget);
                if (box && box->isVisible()) {
                    text = box->text();
                    box->close();
                }
            }
        });
        poll.start(50);
        trigger(window, "&About Revelio");
        QTRY_VERIFY(text.contains("Ashutosh Das"));
        QVERIFY(text.contains("GPL"));
    }

    void playsAnimation_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("gif") << "anim.gif";
        QTest::newRow("webp") << "anim.webp";
    }

    void playsAnimation()
    {
        QFETCH(QString, file);
        if (!QImageReader::supportedImageFormats().contains(file.section('.', -1).toLatin1()))
            QSKIP("Image format plugin is not installed");
        MainWindow window;
        window.resize(400, 300);
        window.show();
        window.open({QStringLiteral(TEST_DATA_DIR "/") + file});
        auto *view = window.findChild<ImageView *>();
        QTRY_VERIFY(view->hasImage());
        auto center = [view] {
            const QImage shot = view->grab().toImage();
            return shot.pixelColor(shot.width() / 2, shot.height() / 2);
        };
        const QColor first = center();
        QTRY_VERIFY(center() != first);
    }
};

QTEST_MAIN(MainWindowTest)
#include "tst_mainwindow.moc"
