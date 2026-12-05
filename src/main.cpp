// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "extraformats.h"
#include "mainwindow.h"
#include "metadata.h"
#include "settingsio.h"

#include <cstdio>
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QLocalServer>
#include <QLocalSocket>
#include <QBuffer>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>

namespace {

QString serverName()
{
    // One server per user.
    const QString name = QStringLiteral("revelio-%1").arg(qHash(QDir::homePath(), size_t(0)));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    // Not in the shared /tmp, where another user could take the name first, but in the
    // runtime folder only this user can enter. Without one there is no single instance.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return runtime.isEmpty() ? QString() : QDir(runtime).filePath(name);
#else
    return name; // macOS: in the user's own temporary folder. Windows: a named pipe.
#endif
}

bool sendToRunningInstance(const QStringList &paths)
{
    if (serverName().isEmpty())
        return false;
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
    if (serverName().isEmpty())
        return;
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
    // Before any setting is read.
    SettingsIO::usePortableStorage(QCoreApplication::arguments().contains(QStringLiteral("--portable")));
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
        {QStringLiteral("portable"),
         QStringLiteral("Keep settings in a revelio-data folder next to the program.")},
        {QStringLiteral("sort"),
         QStringLiteral("name, modified, size, created, dimensions, type or captured."),
         QStringLiteral("field")}});
    parser.addPositionalArgument(QStringLiteral("files"),
                                 QStringLiteral("Images or a folder to open. A single - reads one "
                                                "image from standard input."),
                                 QStringLiteral("[files...]"));
    parser.process(app);

    QStringList paths;
    if (parser.isSet(QStringLiteral("folder")))
        paths << parser.value(QStringLiteral("folder"));
    else
        paths = parser.positionalArguments();
    // "-" is an image on standard input. It is kept in a temporary file while running.
    QTemporaryFile standardInput;
    if (paths.contains(QStringLiteral("-"))) {
        QFile in;
        if (!in.open(stdin, QIODevice::ReadOnly)) {
            qCritical("Cannot read standard input.");
            return 1;
        }
        constexpr qint64 kMaximum = 512LL * 1024 * 1024;
        const QByteArray bytes = in.read(kMaximum);
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        QByteArray format = QImageReader(&buffer).format();
        if (format.isEmpty())
            format = ExtraFormats::suffixFromContent(bytes.left(64));
        if (format.isEmpty()) {
            // Plain stderr: the logging of some distributions goes to the journal instead.
            std::fputs("Standard input is not an image Revelio can read.\n", stderr);
            return 1;
        }
        standardInput.setFileTemplate(QDir::temp().filePath(
            QStringLiteral("revelio-stdin-XXXXXX.") + QString::fromLatin1(format)));
        if (!standardInput.open() || standardInput.write(bytes) != bytes.size()) {
            qCritical("Cannot store the image from standard input.");
            return 1;
        }
        standardInput.flush();
        paths.removeAll(QStringLiteral("-"));
        paths.prepend(standardInput.fileName());
    }
    // Web addresses are not files; they are opened (after a question) once the window is up.
    QStringList urls;
    for (auto it = paths.begin(); it != paths.end();) {
        if (it->startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
            || it->startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
            urls << *it;
            it = paths.erase(it);
        } else {
            ++it;
        }
    }
    for (QString &path : paths)
        path = QFileInfo(path).absoluteFilePath(); // a running instance has another cwd

    const QSettings settings;
    const bool single = settings.value("session/singleInstance", false).toBool()
                        && !parser.isSet(QStringLiteral("new-window"));
    if (single && sendToRunningInstance(paths + urls))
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
        const QStringList fields{"name", "modified", "size", "created", "dimensions", "type", "captured"};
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

    const bool fit = parser.isSet(QStringLiteral("fit"));
    if (fit)
        window.fitForThisRun();

    bool restored = false;
    if (paths.isEmpty() && urls.isEmpty() && settings.value("session/restoreTabs", false).toBool())
        restored = window.restoreSession();
    if (!restored && paths.isEmpty() && urls.isEmpty()
        && settings.value("session/reopen", false).toBool()) {
        const QString last = settings.value("session/last").toString();
        if (QFileInfo::exists(last))
            paths << last;
    }
    window.open(paths);
    if (!urls.isEmpty())
        window.openUrl(QUrl(urls.first()));

    const double zoom = parser.value(QStringLiteral("zoom")).toDouble();
    const int interval = parser.value(QStringLiteral("slideshow-interval")).toInt();
    const bool slideshow = parser.isSet(QStringLiteral("slideshow"));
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
