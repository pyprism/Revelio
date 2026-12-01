// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "mainwindow.h"
#include "metadata.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSettings>

namespace {

QString serverName()
{
    // One server per user.
    return QStringLiteral("revelio-%1").arg(qHash(QDir::homePath(), size_t(0)));
}

bool sendToRunningInstance(const QStringList &paths)
{
    QLocalSocket socket;
    socket.connectToServer(serverName());
    if (!socket.waitForConnected(500))
        return false;
    socket.write(paths.join('\n').toUtf8());
    socket.waitForBytesWritten(1000);
    socket.disconnectFromServer();
    return true;
}

void listen(QLocalServer &server)
{
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(serverName()); // left behind by a crash
    if (!server.listen(serverName()))
        return;
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&server] {
        QLocalSocket *socket = server.nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::disconnected, &server, [socket] {
            const QString text = QString::fromUtf8(socket->readAll());
            MainWindow::openExternally(text.split('\n', Qt::SkipEmptyParts));
            socket->deleteLater();
        });
    });
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("Revelio"));
    QApplication::setApplicationName(QStringLiteral("Revelio"));
    QApplication::setApplicationVersion(QStringLiteral(REVELIO_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("io.github.pyprism.Revelio"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icon/icon.png")));

    // Upper bound for one decoded image. Guards against decompression bombs while
    // still allowing roughly 250 megapixels (Qt's default limit is much lower).
    QImageReader::setAllocationLimit(1024);
    initializeMetadata();

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOptions({
        {QStringLiteral("fullscreen"), QStringLiteral("Start in full screen.")},
        {QStringLiteral("slideshow"), QStringLiteral("Start a slideshow.")},
        {QStringLiteral("slideshow-interval"), QStringLiteral("Seconds per image."),
         QStringLiteral("seconds")},
        {QStringLiteral("fit"), QStringLiteral("Fit images to the window.")},
        {QStringLiteral("zoom"), QStringLiteral("Initial zoom in percent."),
         QStringLiteral("percent")},
        {QStringLiteral("no-preload"), QStringLiteral("Do not preload neighboring images.")},
        {QStringLiteral("new-window"), QStringLiteral("Do not reuse a running window.")},
        {QStringLiteral("folder"), QStringLiteral("Open a folder."), QStringLiteral("path")},
        {QStringLiteral("recursive"), QStringLiteral("Include subfolders.")},
        {QStringLiteral("sort"),
         QStringLiteral("name, modified, size, created, dimensions or type."),
         QStringLiteral("field")}});
    parser.addPositionalArgument(QStringLiteral("files"),
                                 QStringLiteral("Images or a folder to open."),
                                 QStringLiteral("[files...]"));
    parser.process(app);

    QStringList paths;
    if (parser.isSet(QStringLiteral("folder")))
        paths << parser.value(QStringLiteral("folder"));
    else
        paths = parser.positionalArguments();
    for (QString &path : paths)
        path = QFileInfo(path).absoluteFilePath(); // a running instance has another cwd

    const QSettings settings;
    const bool single = settings.value("session/singleInstance", false).toBool()
                        && !parser.isSet(QStringLiteral("new-window"));
    if (single && sendToRunningInstance(paths))
        return 0;

    MainWindow window;
    QLocalServer server;
    if (single)
        listen(server);

    if (parser.isSet(QStringLiteral("no-preload")))
        window.setPreload(false);
    if (parser.isSet(QStringLiteral("recursive")))
        window.setRecursive(true, false);
    if (parser.isSet(QStringLiteral("sort"))) {
        const QStringList fields{"name", "modified", "size", "created", "dimensions", "type"};
        const int field = int(fields.indexOf(parser.value(QStringLiteral("sort"))));
        if (field < 0) {
            qCritical("Unknown sort field.");
            return 1;
        }
        window.setSort(SortKey(field), false);
    }
    window.show();
    if (parser.isSet(QStringLiteral("fullscreen")))
        window.enterFullScreen();

    if (paths.isEmpty() && settings.value("session/reopen", false).toBool()) {
        const QString last = settings.value("session/last").toString();
        if (QFileInfo::exists(last))
            paths << last;
    }
    window.open(paths);

    const double zoom = parser.value(QStringLiteral("zoom")).toDouble();
    const int interval = parser.value(QStringLiteral("slideshow-interval")).toInt();
    const bool slideshow = parser.isSet(QStringLiteral("slideshow"));
    const bool fit = parser.isSet(QStringLiteral("fit"));
    if (zoom > 0 || slideshow) {
        // Both need an image, which loads asynchronously.
        auto *timer = new QTimer(&window);
        auto *view = window.findChild<ImageView *>();
        QObject::connect(timer, &QTimer::timeout, &window, [=, &window] {
            if (!view->hasImage())
                return;
            timer->stop();
            if (zoom > 0 && !fit)
                window.setZoomPercent(zoom);
            if (slideshow)
                window.startSlideshow(interval);
        });
        timer->start(50);
    }

    return app.exec();
}
