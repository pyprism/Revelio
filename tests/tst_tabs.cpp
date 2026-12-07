// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imageview.h"
#include "commandline.h"
#include "mainwindow.h"
#include "metadata.h"

#include <QAbstractButton>
#include <QAction>
#include <QBuffer>
#include <QDir>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QTest>
#include <QTimer>

#include <QMutex>

namespace {
// The files ImageLoader decodes, in order.
QMutex decodedMutex;
QStringList decoded;
void recordDecode(const QString &path, const QSize &, bool finished)
{
    const QMutexLocker locker(&decodedMutex);
    if (!finished)
        decoded << QFileInfo(path).fileName();
}
QStringList takeDecoded()
{
    const QMutexLocker locker(&decodedMutex);
    return std::exchange(decoded, {});
}
} // namespace

// A small web server on this computer, so that downloads can be tested without the internet.
class TestServer : public QObject
{
public:
    QTcpServer server;
    QStringList requests; // the raw head of every request received
    QByteArray png;

    TestServer()
    {
        QImage image(40, 30, QImage::Format_RGB32);
        image.fill(Qt::magenta);
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        server.listen(QHostAddress::LocalHost, 0);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { handle(socket); });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
    }

    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }

private:
    static void reply(QTcpSocket *socket, const QByteArray &status, const QByteArray &type,
                      const QByteArray &body, const QByteArray &extra = {}, qint64 declared = -1)
    {
        socket->write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: "
                      + QByteArray::number(declared >= 0 ? declared : body.size()) + "\r\n" + extra
                      + "Connection: close\r\n\r\n" + body);
        if (declared < 0)
            socket->disconnectFromHost();
    }

    void handle(QTcpSocket *socket)
    {
        const QByteArray head = socket->readAll();
        if (!head.contains("\r\n\r\n"))
            return;
        requests << QString::fromLatin1(head);
        const QByteArray path = head.split(' ').value(1);
        if (path == "/pic.png" || path == "/")
            reply(socket, "200 OK", "image/png", png);
        else if (path == "/redirect")
            reply(socket, "302 Found", "text/plain", {}, "Location: /pic.png\r\n");
        else if (path == "/picture") // no suffix, and a format Qt cannot read
            reply(socket, "200 OK", "application/octet-stream",
                  "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 3\n" + QByteArray(24, char(128)));
        else if (path == "/text")
            reply(socket, "200 OK", "text/plain", "this is not a picture");
        else if (path == "/big") // promises 200 MB and then says nothing
            reply(socket, "200 OK", "image/png", {}, {}, 200LL * 1024 * 1024);
        else
            reply(socket, "404 Not Found", "text/plain", "no");
    }
};

class TabsTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    static QImage solid(const QColor &color)
    {
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(color);
        return image;
    }
    static ImageView *view(MainWindow &window) { return window.findChild<ImageView *>(); }
    static QString status(MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>("status")->text();
    }
    static QString title(MainWindow &window) { return window.windowTitle().section(' ', 0, 0); }
    static QTabBar *tabs(MainWindow &window) { return window.findChild<QTabBar *>("tabs"); }
    static void trigger(MainWindow &window, const char *id)
    {
        QAction *action = window.findChild<QAction *>(id);
        QVERIFY2(action, id);
        action->trigger();
    }
    // Makes a folder with the named images.
    static void folder(QTemporaryDir &dir, const QStringList &names)
    {
        QVERIFY(dir.isValid());
        for (const QString &name : names)
            QVERIFY(solid(Qt::red).save(dir.filePath(name)));
    }
    // Answers the next message box with a button, and keeps its text.
    QString m_lastBox;
    void answerBox(QMessageBox::StandardButton button)
    {
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this, timer, button] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *box = qobject_cast<QMessageBox *>(widget);
                if (box && box->isVisible()) {
                    m_lastBox = box->text();
                    timer->stop();
                    timer->deleteLater();
                    if (QAbstractButton *b = box->button(button))
                        b->click();
                    else
                        box->accept();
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
        m_lastBox.clear();
    }

    void cleanup()
    {
        qDeleteAll(findChildren<QTimer *>(Qt::FindDirectChildrenOnly));
    }

    // ------------------------------------------------------------ tabs

    void aWindowStartsWithOneHiddenTab()
    {
        MainWindow window;
        window.show();
        QCOMPARE(window.tabCount(), 1);
        QVERIFY(tabs(window));
        QVERIFY(!tabs(window)->isVisible());
    }

    void eachTabKeepsItsFolderAndPosition()
    {
        QTemporaryDir a, b;
        folder(a, {"a1.png", "a2.png", "a3.png"});
        folder(b, {"b1.png", "b2.png"});
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({a.path()});
        QTRY_COMPARE(title(window), QStringLiteral("a1.png"));
        trigger(window, "next");
        QTRY_COMPARE(title(window), QStringLiteral("a2.png"));

        window.newTab({b.path()});
        QCOMPARE(window.tabCount(), 2);
        QCOMPARE(window.currentTab(), 1);
        QTRY_VERIFY(tabs(window)->isVisible());
        QTRY_COMPARE(title(window), QStringLiteral("b1.png"));
        QTRY_VERIFY(status(window).startsWith("1 of 2"));
        QCOMPARE(tabs(window)->tabText(0), QStringLiteral("a2.png"));
        QTRY_COMPARE(tabs(window)->tabText(1), QStringLiteral("b1.png"));

        tabs(window)->setCurrentIndex(0); // the user clicks the first tab
        QTRY_COMPARE(title(window), QStringLiteral("a2.png"));
        QTRY_VERIFY(status(window).startsWith("2 of 3"));
        tabs(window)->setCurrentIndex(1);
        QTRY_COMPARE(title(window), QStringLiteral("b1.png"));
        trigger(window, "previousTab");
        QTRY_COMPARE(title(window), QStringLiteral("a2.png"));
        trigger(window, "nextTab");
        QTRY_COMPARE(title(window), QStringLiteral("b1.png"));
    }

    void onlyTheCurrentTabHoldsAnImage()
    {
        QTemporaryDir a, b;
        folder(a, {"a1.png"});
        folder(b, {"b1.png"});
        MainWindow window;
        window.show();
        window.open({a.path()});
        QTRY_VERIFY(view(window)->hasImage());
        window.newTab();
        QTRY_VERIFY(!view(window)->hasImage()); // the new tab is empty, nothing stays in memory
        QVERIFY(view(window)->message().contains("No image"));
        window.open({b.path()});
        QTRY_COMPARE(title(window), QStringLiteral("b1.png"));
    }

    void tabsCanBeClosedAndMoved()
    {
        QTemporaryDir a, b, c;
        folder(a, {"a.png"});
        folder(b, {"b.png"});
        folder(c, {"c.png"});
        MainWindow window;
        window.resize(900, 600);
        window.show();
        window.open({a.path()});
        QTRY_COMPARE(title(window), QStringLiteral("a.png"));
        window.newTab({b.path()});
        QTRY_COMPARE(title(window), QStringLiteral("b.png"));
        window.newTab({c.path()});
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
        QCOMPARE(window.tabCount(), 3);

        // Dragging the last tab to the front keeps each tab's content with it.
        tabs(window)->moveTab(2, 0);
        QCOMPARE(tabs(window)->currentIndex(), 0);
        QCOMPARE(window.currentTab(), 0);
        tabs(window)->setCurrentIndex(1);
        QTRY_COMPARE(title(window), QStringLiteral("a.png"));
        tabs(window)->setCurrentIndex(2);
        QTRY_COMPARE(title(window), QStringLiteral("b.png"));
        tabs(window)->setCurrentIndex(0);
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));

        // Closing the current tab shows its neighbor; closing another keeps the current one.
        window.closeTab(0);
        QCOMPARE(window.tabCount(), 2);
        QTRY_COMPARE(title(window), QStringLiteral("a.png"));
        window.closeTab(1);
        QCOMPARE(window.tabCount(), 1);
        QCOMPARE(window.currentTab(), 0);
        QTRY_COMPARE(title(window), QStringLiteral("a.png"));
        QTRY_VERIFY(!tabs(window)->isVisible());
        // The last tab is the window.
        window.closeTab(0);
        QVERIFY(!window.isVisible());
    }

    void closingATabBeforeTheCurrentOneKeepsTheView()
    {
        QTemporaryDir a, b, c;
        folder(a, {"a.png"});
        folder(b, {"b.png"});
        folder(c, {"c.png"});
        MainWindow window;
        window.show();
        window.open({a.path()});
        window.newTab({b.path()});
        window.newTab({c.path()});
        QTRY_COMPARE(title(window), QStringLiteral("c.png"));
        window.closeTab(0);
        QCOMPARE(window.currentTab(), 1);
        QCOMPARE(window.tabCount(), 2);
        QCOMPARE(title(window), QStringLiteral("c.png"));
        QCOMPARE(tabs(window)->currentIndex(), 1);
    }

    void tabsHaveTheirOwnFilters()
    {
        QTemporaryDir dir;
        folder(dir, {"cat1.png", "cat2.png", "dog1.png"});
        MainWindow window;
        window.show();
        window.open({dir.path()});
        QTRY_VERIFY(status(window).startsWith("1 of 3"));
        window.newTab({dir.path()});
        QTRY_VERIFY(status(window).startsWith("1 of 3"));
        // Filter only the second tab by name.
        QTimer::singleShot(100, [&] {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *dialog = qobject_cast<QInputDialog *>(w)) {
                    if (dialog->isVisible()) {
                        dialog->setTextValue("dog");
                        dialog->accept();
                    }
                }
            }
        });
        trigger(window, "filter");
        QTRY_VERIFY(status(window).startsWith("1 of 1"));
        tabs(window)->setCurrentIndex(0);
        QTRY_VERIFY(status(window).startsWith("1 of 3"));
        tabs(window)->setCurrentIndex(1);
        QTRY_VERIFY(status(window).startsWith("1 of 1"));
    }

    void tabCommandsHaveKeys()
    {
        MainWindow window;
        for (const char *id : {"newTab", "closeTab", "nextTab", "previousTab", "openInNewTab", "openUrl"}) {
            QAction *action = window.findChild<QAction *>(id);
            QVERIFY2(action, id);
            QVERIFY2(!action->shortcuts().isEmpty(), id);
        }
    }

    // ------------------------------------------------------------ session

    void windowsAndTabsComeBack()
    {
        QSettings().setValue("session/restoreTabs", true);
        QTemporaryDir a, b, c;
        folder(a, {"a1.png", "a2.png"});
        folder(b, {"b1.png"});
        folder(c, {"c1.png", "c2.png", "c3.png"});
        {
            MainWindow first;
            first.resize(900, 600);
            first.show();
            first.open({a.path()});
            QTRY_COMPARE(title(first), QStringLiteral("a1.png"));
            trigger(first, "next");
            QTRY_COMPARE(title(first), QStringLiteral("a2.png"));
            first.newTab({b.path()});
            QTRY_COMPARE(title(first), QStringLiteral("b1.png"));
            tabs(first)->setCurrentIndex(0);
            QTRY_COMPARE(title(first), QStringLiteral("a2.png"));

            MainWindow second;
            second.show();
            second.open({c.path()});
            QTRY_COMPARE(title(second), QStringLiteral("c1.png"));

            MainWindow::saveSessionNow();
            const QJsonArray saved = QJsonDocument::fromJson(
                QSettings().value("session/windows").toString().toUtf8()).array();
            QCOMPARE(saved.size(), 2);
            // The most recently used window comes first; find each by its tab count.
            QList<int> counts;
            for (const QJsonValue &window : saved) {
                counts << window.toObject()["tabs"].toArray().size();
                if (counts.last() == 2)
                    QCOMPARE(window.toObject()["active"].toInt(), 0);
            }
            std::sort(counts.begin(), counts.end());
            QCOMPARE(counts, QList<int>({1, 2}));
        }
        // A new run: the windows and tabs are as they were, at the same images.
        ImageLoader::setDecodeObserver(recordDecode);
        takeDecoded();
        MainWindow again;
        again.resize(900, 600);
        again.show();
        QVERIFY(again.restoreSession());
        const auto windows = MainWindow::openWindows();
        QCOMPARE(windows.size(), 2);
        // Which window got which saved one depends on their order; find them by content.
        MainWindow *tabbed = nullptr, *single = nullptr;
        for (MainWindow *w : windows)
            (w->tabCount() == 2 ? tabbed : single) = w;
        QTRY_VERIFY(tabbed && single);
        QTRY_COMPARE(title(*tabbed), QStringLiteral("a2.png")); // the active tab, at the same image
        QTRY_COMPARE(title(*single), QStringLiteral("c1.png"));
        QTest::qWait(200);
        ImageLoader::setDecodeObserver(nullptr);
        // The tab that is not shown has read nothing yet.
        QVERIFY2(!takeDecoded().contains("b1.png"), "a tab in the background was opened");
        QCOMPARE(tabs(*tabbed)->tabText(1), QStringLiteral("b1.png"));
        tabs(*tabbed)->setCurrentIndex(1);
        QTRY_COMPARE(title(*tabbed), QStringLiteral("b1.png"));
        QCOMPARE(tabbed->tabCount(), 2);
        QTRY_COMPARE(title(*single), QStringLiteral("c1.png"));
        for (MainWindow *w : windows) {
            if (w != &again)
                w->close();
        }
    }

    // The second tab was the active one: the first, restored in the background, still
    // shows its folder when chosen, and stays in the saved session.
    void aBackgroundFirstTabComesBack()
    {
        QSettings().setValue("session/restoreTabs", true);
        QTemporaryDir a, b;
        folder(a, {"a1.png", "a2.png"});
        folder(b, {"b1.png"});
        {
            MainWindow window;
            window.show();
            window.open({a.path()});
            QTRY_COMPARE(title(window), QStringLiteral("a1.png"));
            window.newTab({b.path()});
            QTRY_COMPARE(title(window), QStringLiteral("b1.png"));
            MainWindow::saveSessionNow();
        }
        MainWindow again;
        again.show();
        QVERIFY(again.restoreSession());
        QTRY_COMPARE(title(again), QStringLiteral("b1.png"));
        QCOMPARE(again.currentTab(), 1);
        MainWindow::saveSessionNow();
        const QJsonArray tabsSaved = QJsonDocument::fromJson(QSettings().value("session/windows").toString().toUtf8())
                                         .array().first().toObject()["tabs"].toArray();
        QCOMPARE(tabsSaved.size(), 2);
        QCOMPARE(tabsSaved.at(0).toObject()["directory"].toString(), a.path());
        tabs(again)->setCurrentIndex(0);
        QTRY_COMPARE(title(again), QStringLiteral("a1.png"));
    }

    void aSavedListWithoutAFolderComesBack()
    {
        QSettings().setValue("session/restoreTabs", true);
        QTemporaryDir dir;
        folder(dir, {"x.png", "y.png", "z.png"});
        {
            MainWindow window;
            window.show();
            window.open({dir.filePath("x.png"), dir.filePath("z.png")}); // two files, not the folder
            QTRY_COMPARE(title(window), QStringLiteral("x.png"));
            trigger(window, "next");
            QTRY_COMPARE(title(window), QStringLiteral("z.png"));
            MainWindow::saveSessionNow();
        }
        ImageLoader::setDecodeObserver(recordDecode);
        takeDecoded();
        MainWindow again;
        again.show();
        QVERIFY(again.restoreSession());
        QTRY_COMPARE(title(again), QStringLiteral("z.png"));
        QTRY_VERIFY(status(again).startsWith("2 of 2"));
        QTRY_VERIFY(view(again)->hasImage());
        QTest::qWait(100);
        ImageLoader::setDecodeObserver(nullptr);
        // The saved image is the first one decoded; x.png only as a neighbor, after it.
        const QStringList order = takeDecoded();
        QVERIFY2(!order.isEmpty() && order.first() == "z.png", qPrintable(order.join(' ')));
    }

    void nothingIsRestoredWhenNothingWasSaved()
    {
        MainWindow window;
        QVERIFY(!window.restoreSession());
    }

    void damagedSessionDataIsIgnored()
    {
        QSettings().setValue("session/windows", "{not json");
        MainWindow window;
        QVERIFY(!window.restoreSession());
        QSettings().setValue("session/windows", QStringLiteral("[{\"tabs\":[{\"directory\":\"/nowhere\"}]}]"));
        MainWindow other;
        other.show();
        QVERIFY(other.restoreSession()); // nothing to show, but no crash
        QCOMPARE(other.tabCount(), 1);
    }

    // ------------------------------------------------------------ URLs

    void anImageIsDownloadedAndShown()
    {
        QElapsedTimer clock;
        clock.start();
        TestServer web;
        MainWindow window;
        window.show();
        answerBox(QMessageBox::Ok); // a failure would otherwise block here; its text is kept
        qInfo("window shown after %lld ms", clock.elapsed());
        window.openUrl(QUrl(web.base() + "/pic.png"), false);
        qInfo("openUrl returned after %lld ms (requests so far: %d)", clock.elapsed(), int(web.requests.size()));
        QTRY_VERIFY2_WITH_TIMEOUT(title(window) == QStringLiteral("pic.png"),
                                  qPrintable("title " + title(window) + ", message: " + m_lastBox), 10000);
        QTRY_VERIFY(view(window)->hasImage());
        QCOMPARE(view(window)->imageSize(), QSize(40, 30));
        QCOMPARE(web.requests.size(), 1);
        // Only what is needed is sent: no cookies, no credentials, and a plain agent.
        const QString request = web.requests.first();
        QVERIFY(request.contains("user-agent: Revelio\r\n", Qt::CaseInsensitive)); // case of the name varies
        QVERIFY(!request.contains("Cookie", Qt::CaseInsensitive));
        QVERIFY(!request.contains("Authorization", Qt::CaseInsensitive));
        QVERIFY(!request.contains("Referer", Qt::CaseInsensitive));
    }

    void aSlideshowOfAnAddressStartsOnTheDownload()
    {
        TestServer web;
        MainWindow window;
        window.show();
        CommandLine::Request request;
        request.urls = QStringList{web.base() + "/pic.png"};
        request.slideshow = true;
        request.intervalMs = 3000;
        answerBox(QMessageBox::Yes);
        window.openRequest(request);
        QVERIFY(!window.inSlideshow()); // nothing to show yet
        QTRY_VERIFY_WITH_TIMEOUT(title(window) == QStringLiteral("pic.png"), 10000);
        QTRY_VERIFY(window.inSlideshow());
        window.findChild<QAction *>("slideshow")->trigger(); // stops it
        QTRY_VERIFY(!window.inSlideshow());
        // Declined: no slideshow, and none for a download that comes later.
        MainWindow other;
        other.show();
        answerBox(QMessageBox::No);
        other.openRequest(request);
        QVERIFY(!other.inSlideshow());
        other.openUrl(QUrl(web.base() + "/pic.png"), false);
        QTRY_VERIFY_WITH_TIMEOUT(title(other) == QStringLiteral("pic.png"), 10000);
        QTest::qWait(200);
        QVERIFY(!other.inSlideshow());
    }

    void anExtraFormatCanBeDownloaded()
    {
        TestServer web;
        MainWindow window;
        window.show();
        answerBox(QMessageBox::Ok);
        window.openUrl(QUrl(web.base() + "/picture"), false);
        QTRY_VERIFY2_WITH_TIMEOUT(title(window) == QStringLiteral("picture.hdr"),
                                  qPrintable("title " + title(window) + ", message: " + m_lastBox), 10000);
        QTRY_VERIFY(view(window)->hasImage());
        QCOMPARE(view(window)->imageSize(), QSize(3, 2));
    }

    void redirectsAreFollowed()
    {
        TestServer web;
        MainWindow window;
        window.show();
        window.openUrl(QUrl(web.base() + "/redirect"), false);
        QTRY_COMPARE_WITH_TIMEOUT(title(window), QStringLiteral("redirect.png"), 10000);
        QCOMPARE(web.requests.size(), 2);
    }

    void aNameFromTheAddressGetsAnExtension()
    {
        TestServer web;
        MainWindow window;
        window.show();
        window.openUrl(QUrl(web.base() + "/"), false); // no file name at all
        QTRY_COMPARE_WITH_TIMEOUT(title(window), QStringLiteral("image.png"), 10000);
    }

    void nothingIsSentUntilTheUserAgrees()
    {
        TestServer web;
        MainWindow window;
        window.show();
        answerBox(QMessageBox::No);
        window.openUrl(QUrl(web.base() + "/pic.png")); // asks first
        QTRY_VERIFY(!m_lastBox.isEmpty());
        QVERIFY(m_lastBox.contains("127.0.0.1"));
        QVERIFY(m_lastBox.contains("Nothing else is sent"));
        QTest::qWait(300);
        QCOMPARE(web.requests.size(), 0);
        QVERIFY(!view(window)->hasImage());

        m_lastBox.clear();
        answerBox(QMessageBox::Yes);
        window.openUrl(QUrl(web.base() + "/pic.png"));
        QTRY_COMPARE_WITH_TIMEOUT(title(window), QStringLiteral("pic.png"), 10000);
        QCOMPARE(web.requests.size(), 1);
    }

    void thingsThatAreNotImagesAreRefused()
    {
        TestServer web;
        MainWindow window;
        window.show();
        answerBox(QMessageBox::Ok);
        window.openUrl(QUrl(web.base() + "/text"), false);
        QTRY_VERIFY_WITH_TIMEOUT(m_lastBox.contains("not an image"), 10000);
        QVERIFY(!view(window)->hasImage());
    }

    void errorsAreReported()
    {
        TestServer web;
        MainWindow window;
        window.show();
        answerBox(QMessageBox::Ok);
        window.openUrl(QUrl(web.base() + "/missing"), false);
        QTRY_VERIFY_WITH_TIMEOUT(m_lastBox.contains("failed"), 10000);
    }

    void tooLargeFilesAreStoppedByTheirSize()
    {
        TestServer web;
        MainWindow window;
        window.show();
        answerBox(QMessageBox::Ok);
        window.openUrl(QUrl(web.base() + "/big"), false);
        QTRY_VERIFY_WITH_TIMEOUT(m_lastBox.contains("larger than"), 10000);
        QVERIFY(!view(window)->hasImage());
    }

    void onlyWebAddressesWithoutPasswordsAreAccepted()
    {
        TestServer web;
        MainWindow window;
        window.show();
        for (const QString &address : {QStringLiteral("file:///etc/passwd"), QStringLiteral("ftp://example.com/a.png"),
                                       QStringLiteral("javascript:alert(1)"), QStringLiteral("http:///nohost"),
                                       QStringLiteral("not an address"),
                                       QStringLiteral("http://user:secret@127.0.0.1:%1/pic.png").arg(web.server.serverPort())}) {
            m_lastBox.clear();
            answerBox(QMessageBox::Ok);
            window.openUrl(QUrl(address), false);
            QTRY_VERIFY2(!m_lastBox.isEmpty(), qPrintable(address));
        }
        QCOMPARE(web.requests.size(), 0);
        QVERIFY(!view(window)->hasImage());
    }

    void downloadsAreRemovedWhenTheWindowIsGone()
    {
        TestServer web;
        QString path;
        {
            MainWindow window;
            window.show();
            window.openUrl(QUrl(web.base() + "/pic.png"), false);
            QTRY_COMPARE_WITH_TIMEOUT(title(window), QStringLiteral("pic.png"), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!view(window)->path().isEmpty()
                                         && QFileInfo::exists(view(window)->path()), 10000);
            path = view(window)->path();
        }
        QVERIFY(!QFileInfo::exists(path));
    }

    void externalOpeningSplitsWebAddressesFromFiles()
    {
        TestServer web;
        QTemporaryDir dir;
        folder(dir, {"here.png"});
        MainWindow window;
        window.show();
        answerBox(QMessageBox::Yes);
        MainWindow::openExternally({dir.filePath("here.png"), web.base() + "/pic.png"});
        QTRY_COMPARE_WITH_TIMEOUT(title(window), QStringLiteral("pic.png"), 10000);
        QVERIFY(m_lastBox.contains("127.0.0.1")); // it asked
    }
};

QTEST_MAIN(TabsTest)
#include "tst_tabs.moc"
