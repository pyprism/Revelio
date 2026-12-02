// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageloader.h"
#include "imageview.h"
#include "mainwindow.h"
#include "metadata.h"
#include "playlist.h"
#include "tools.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QMenuBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

// Timings of the things a user waits for. They print numbers and only fail when
// something is far slower than it should be, so that a slow CI machine does not
// break the build but a real slowdown does.
class BenchTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;
    QTemporaryDir m_dir;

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

    void navigation()
    {
        MainWindow window;
        window.resize(1200, 800);
        window.show();
        window.open({m_dir.filePath("p0.jpg")});
        auto *view = window.findChild<ImageView *>();
        QTRY_VERIFY_WITH_TIMEOUT(view->hasImage(), 15000);
        auto *next = window.findChild<QAction *>("next");
        QList<qint64> times;
        QElapsedTimer timer;
        for (int i = 0; i < 5; ++i) {
            const QString before = window.windowTitle();
            timer.start();
            next->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(window.windowTitle() != before && view->hasImage(), 15000);
            times << timer.elapsed();
        }
        std::sort(times.begin(), times.end());
        qInfo("next image (12 MP, preloaded): median %lld ms, worst %lld ms", times.at(2), times.last());
        QVERIFY(times.last() < 10000);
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
        const auto similar = Duplicates::similar(files.mid(6), 6);
        qInfo("compare 300 small images: %lld ms (%lld groups)", timer.elapsed(), qint64(similar.size()));
        QVERIFY(timer.elapsed() < 20000);
    }
};

QTEST_MAIN(BenchTest)
#include "tst_bench.moc"
