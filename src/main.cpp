// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "commandline.h"
#include "settings.h"
#include "extraformats.h"
#include "imagepipeline.h"
#include "mainwindow.h"
#include "metadata.h"
#include "settingsio.h"

#include <QScreen>
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX // keep std::min and std::max usable
#endif
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

enum ExitCode { kSuccess = 0, kFailure = 1, kUsage = 2 };

// Whether anyone reads stdout and stderr. A desktop launch has no terminal: its errors
// are shown in the window (or, on Windows, in a message box) instead.
#ifdef Q_OS_WIN
bool g_outputIsRead = true;
#endif
bool g_errorsAreRead = false;

void setUpOutput()
{
#ifdef Q_OS_WIN
    // A GUI program gets no console. Output already going somewhere (a pipe, a file) is
    // left alone; otherwise it goes to the console Revelio was started from, if any.
    auto redirected = [](DWORD id) {
        const HANDLE handle = GetStdHandle(id);
        return handle != nullptr && handle != INVALID_HANDLE_VALUE;
    };
    g_outputIsRead = redirected(STD_OUTPUT_HANDLE);
    g_errorsAreRead = redirected(STD_ERROR_HANDLE);
    if ((!g_outputIsRead || !g_errorsAreRead) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *stream = nullptr;
        if (!g_outputIsRead)
            g_outputIsRead = freopen_s(&stream, "CONOUT$", "w", stdout) == 0;
        if (!g_errorsAreRead)
            g_errorsAreRead = freopen_s(&stream, "CONOUT$", "w", stderr) == 0;
    }
    // An image arrives on standard input as bytes, not as text.
    if (_fileno(stdin) >= 0)
        _setmode(_fileno(stdin), _O_BINARY);
#else
    g_errorsAreRead = isatty(STDERR_FILENO);
#endif
    // Qt's own switch for "the log is read on stderr", which the tests set too.
    if (qEnvironmentVariableIsSet("QT_FORCE_STDERR_LOGGING"))
        g_errorsAreRead = true;
}

// The arguments with every file name intact: on Windows argv is in the ANSI code page.
QStringList arguments(int argc, char *argv[])
{
    QStringList list;
#ifdef Q_OS_WIN
    int count = 0;
    if (LPWSTR *wide = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 0; i < count; ++i)
            list << QString::fromWCharArray(wide[i]);
        LocalFree(wide);
        return list;
    }
#endif
    for (int i = 0; i < argc; ++i)
        list << QString::fromLocal8Bit(argv[i]);
    return list;
}

void print(FILE *stream, const QString &text)
{
    // Plain stdio: the Qt log goes to the journal on some distributions.
    const QByteArray bytes = text.toLocal8Bit();
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stream);
    std::fflush(stream);
}

void report(const QString &text)
{
    print(stderr, QStringLiteral("revelio: ") + text + QLatin1Char('\n'));
}

// Help, the version or a mistake, where it can be read.
void show(int &argc, char **argv, const QString &text, bool isError)
{
#ifdef Q_OS_WIN
    if (!(isError ? g_errorsAreRead : g_outputIsRead)) {
        QApplication app(argc, argv);
        QMessageBox box(isError ? QMessageBox::Warning : QMessageBox::Information, QStringLiteral("Revelio"),
                        QStringLiteral("<pre>%1</pre>").arg(text.toHtmlEscaped()));
        box.setTextFormat(Qt::RichText);
        box.exec();
        return;
    }
#else
    Q_UNUSED(argc)
    Q_UNUSED(argv)
#endif
    print(isError ? stderr : stdout, text);
}

bool standardInputIsTerminal()
{
#ifdef Q_OS_WIN
    const int handle = _fileno(stdin);
    return handle < 0 || _isatty(handle);
#else
    return isatty(STDIN_FILENO);
#endif
}

// Stores the image on standard input in `folder`, for the window to open.
int readStandardInput(CommandLine::Request *request, const QTemporaryDir &folder)
{
    constexpr qint64 kMaximum = 512LL * 1024 * 1024;
    QByteArray bytes;
    char chunk[1 << 16];
    size_t count = 0;
    while ((count = std::fread(chunk, 1, sizeof chunk, stdin)) > 0) {
        if (bytes.size() + qint64(count) > kMaximum) {
            report(QStringLiteral("the image on standard input is larger than 512 MB."));
            return kFailure;
        }
        bytes.append(chunk, qsizetype(count));
    }
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QByteArray format = QImageReader(&buffer).format();
    if (format.isEmpty())
        format = ExtraFormats::suffixFromContent(bytes.left(64));
    if (format.isEmpty()) {
        report(QStringLiteral("standard input is not an image Revelio can read."));
        return kFailure;
    }
    const QString path = folder.filePath(QStringLiteral("standard-input.") + QString::fromLatin1(format));
    QFile file(path);
    if (!folder.isValid() || !file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
        report(QStringLiteral("the image from standard input could not be stored."));
        return kFailure;
    }
    request->standardInputFile = path;
    return kSuccess;
}

// A local socket (or, on Windows, pipe) name of this user's.
QString localName(const QString &prefix)
{
    const QString name = QStringLiteral("%1-%2").arg(prefix).arg(qHash(QDir::homePath(), size_t(0)));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    // Not in the shared /tmp, where another user could take the name first, but in the
    // runtime folder only this user can enter. Without one there is no single instance.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return runtime.isEmpty() ? QString() : QDir(runtime).filePath(name);
#else
    return name; // macOS: in the user's own temporary folder. Windows: a named pipe.
#endif
}

QString serverName()
{
    // One server per user. "2": requests are JSON; an older running copy is not asked.
    return localName(QStringLiteral("revelio-2"));
}

// Windows' Explorer starts one Revelio per selected file. Those started together gather
// in the first one, which opens them as one list. Returns the files to open, or nothing
// if they were handed to the first one.
std::optional<QStringList> gather(const QStringList &paths)
{
    const QString name = localName(QStringLiteral("revelio-gather"));
    if (name.isEmpty())
        return paths;
    QLockFile lock((QDir::isAbsolutePath(name) ? name : QDir::temp().filePath(name)) + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) {
        // Another one leads; it may not be listening yet.
        QElapsedTimer waited;
        waited.start();
        while (waited.elapsed() < 2000) {
            QLocalSocket socket;
            socket.connectToServer(name);
            if (socket.waitForConnected(200)) {
                socket.write(QJsonDocument(QJsonArray::fromStringList(paths)).toJson(QJsonDocument::Compact));
                socket.disconnectFromServer();
                if (socket.state() != QLocalSocket::UnconnectedState)
                    socket.waitForDisconnected(2000);
                return std::nullopt;
            }
            QThread::msleep(50);
        }
        return paths; // nobody answered: open them here
    }

    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(name); // the lock is ours, so nothing answers on it
    if (!server.listen(name))
        return paths;
    QStringList all = paths;
    QEventLoop loop;
    QTimer quiet; // half a second without a newcomer ends the gathering
    quiet.setSingleShot(true);
    quiet.setInterval(500);
    QObject::connect(&quiet, &QTimer::timeout, &loop, &QEventLoop::quit);
    QTimer::singleShot(3000, &loop, &QEventLoop::quit); // three seconds at most
    QObject::connect(&server, &QLocalServer::newConnection, &loop, [&] {
        while (QLocalSocket *socket = server.nextPendingConnection()) {
            auto receive = [&all, &quiet, socket] {
                const QJsonArray array = QJsonDocument::fromJson(socket->readAll()).array();
                for (const QJsonValue &value : array) {
                    const QString path = value.toString();
                    if (QDir::isAbsolutePath(path) && !all.contains(path))
                        all << path;
                }
                quiet.start();
                socket->deleteLater();
            };
            if (socket->state() == QLocalSocket::UnconnectedState)
                receive();
            else
                QObject::connect(socket, &QLocalSocket::disconnected, &loop, receive);
        }
    });
    quiet.start();
    loop.exec();
    server.close();
    return all;
}

enum class Handover { Done, NoneRunning, NoAnswer };

Handover handOver(const CommandLine::Request &request)
{
    const QString name = serverName();
    if (name.isEmpty())
        return Handover::NoneRunning;
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(1000)) {
        const auto error = socket.error();
        return error == QLocalSocket::ServerNotFoundError || error == QLocalSocket::ConnectionRefusedError
                   ? Handover::NoneRunning
                   : Handover::NoAnswer; // running, but busy: its name must not be taken
    }
    socket.write(QJsonDocument(request.toJson()).toJson(QJsonDocument::Compact));
    socket.disconnectFromServer(); // after what was written has gone
    if (socket.state() != QLocalSocket::UnconnectedState)
        socket.waitForDisconnected(3000);
    return Handover::Done;
}

void listen(QLocalServer &server)
{
    const QString name = serverName();
    if (name.isEmpty())
        return;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(name); // left behind by a crash: nothing answered on it
    if (!server.listen(name))
        return;
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&server] {
        while (QLocalSocket *socket = server.nextPendingConnection()) {
            auto receive = [socket] {
                const QJsonDocument document = QJsonDocument::fromJson(socket->readAll());
                if (const auto request = CommandLine::Request::fromJson(document.object()))
                    MainWindow::openFromOutside(*request);
                socket->deleteLater();
            };
            if (socket->state() == QLocalSocket::UnconnectedState)
                receive(); // it was quicker than us
            else
                QObject::connect(socket, &QLocalSocket::disconnected, &server, receive);
        }
    });
}

} // namespace

int main(int argc, char *argv[])
{
    setUpOutput();
    QCoreApplication::setOrganizationName(QStringLiteral("Revelio"));
    QCoreApplication::setApplicationName(QStringLiteral("Revelio"));
    QCoreApplication::setApplicationVersion(QStringLiteral(REVELIO_VERSION));

    // Before any window or display is needed: help and mistakes are answered anywhere,
    // over ssh as well.
    const CommandLine::Result parsed = CommandLine::parse(arguments(argc, argv), QDir::currentPath());
    switch (parsed.action) {
    case CommandLine::Action::Help:
        show(argc, argv, CommandLine::helpText(), false);
        return kSuccess;
    case CommandLine::Action::Version: {
        // Plugins and system codecs are looked up through an application object; one
        // without a GUI, so that no display is needed.
        QCoreApplication core(argc, argv);
        QString text = QStringLiteral("Revelio %1\n").arg(QStringLiteral(REVELIO_VERSION));
        text += QStringLiteral("Qt %1 (built with %2)\n").arg(QString::fromLatin1(qVersion()), QStringLiteral(QT_VERSION_STR));
        text += QStringLiteral("Image formats beyond Qt's: %1\n").arg(ExtraFormats::describe());
#ifdef REVELIO_HAVE_EXIV2
        text += QStringLiteral("Metadata: Exiv2\n");
#else
        text += QStringLiteral("Metadata: Qt only (built without Exiv2)\n");
#endif
        show(argc, argv, text, false);
        return kSuccess;
    }
    case CommandLine::Action::ListFormats: {
        QCoreApplication core(argc, argv);
        QStringList formats;
        const auto qt = QImageReader::supportedImageFormats();
        for (const QByteArray &format : qt)
            formats << QString::fromLatin1(format).toLower();
        formats += ExtraFormats::suffixes();
        formats.sort();
        formats.removeDuplicates();
        show(argc, argv, formats.join(QLatin1Char('\n')) + QLatin1Char('\n'), false);
        return kSuccess;
    }
    case CommandLine::Action::Error: {
        QString text = QStringLiteral("revelio: %1\n").arg(parsed.error);
        if (!parsed.hint.isEmpty())
            text += parsed.hint + QLatin1Char('\n');
        show(argc, argv, text, true);
        return kUsage;
    }
    case CommandLine::Action::Run:
        break;
    }
    for (const QString &warning : parsed.warnings)
        report(warning);
    CommandLine::Request request = parsed.request;

    // Before the GUI too: a missing file is reported from a terminal without a display.
    QStringList missing;
    for (const QString &path : std::as_const(request.paths)) {
        if (!QFileInfo::exists(path))
            missing << path;
    }
    if (!missing.isEmpty()) {
        const bool nothingElse = missing.size() == request.paths.size() && request.urls.isEmpty()
                                 && !request.standardInput;
        for (const QString &path : std::as_const(missing)) {
            const QString shown = QDir::toNativeSeparators(path);
            report(nothingElse ? QStringLiteral("%1: no such file or folder.").arg(shown)
                               : QStringLiteral("skipping %1: no such file or folder.").arg(shown));
        }
        if (nothingElse && g_errorsAreRead)
            return kFailure;
        // From a desktop launch nobody reads that: the window shows the error instead.
        if (!nothingElse) {
            for (const QString &path : std::as_const(missing))
                request.paths.removeAll(path);
        }
    }

    if (request.standardInput && standardInputIsTerminal()) {
        report(QStringLiteral("nothing is piped to standard input. Example: cat a.png | revelio -"));
        return kUsage;
    }

    QApplication app(argc, argv);
    QApplication::setDesktopFileName(QStringLiteral("io.github.pyprism.Revelio"));
    // Before any setting is read.
    SettingsIO::usePortableStorage(request.portable);
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icon/icon.png")));

    // Upper bound for one decoded image. Guards against decompression bombs while
    // still allowing roughly 250 megapixels (Qt's default limit is much lower).
    QImageReader::setAllocationLimit(1024);
    initializeMetadata();

    // The image from standard input, kept in a private folder while Revelio runs.
    std::unique_ptr<QTemporaryDir> standardInputFolder;
    if (request.standardInput) {
        standardInputFolder = std::make_unique<QTemporaryDir>();
        const int code = readStandardInput(&request, *standardInputFolder);
        if (code != kSuccess)
            return code;
    }

    if (request.gather && !request.paths.isEmpty()) {
        const std::optional<QStringList> gathered = gather(request.paths);
        if (!gathered)
            return kSuccess; // the first one opens it
        request.paths = *gathered;
        // Explorer's order is no order: the saved one is used.
        if (request.paths.size() > 1)
            Playlist::sort(request.paths, SortKey(qBound(0, Settings::sortKey.value(), 6)),
                           Settings::sortDescending.value());
    }
    const bool single = Settings::singleInstance.value() && !request.newWindow;
    // An image from standard input lives only as long as this process, so it is never
    // handed over; and this process then stays out of the running one's way.
    const bool handOverAllowed = single && request.standardInputFile.isEmpty();
    Handover handover = Handover::NoAnswer;
    if (handOverAllowed) {
        handover = handOver(request);
        if (handover == Handover::Done)
            return kSuccess;
    }

    // One picture to show: decode it while the window is being built. At the size of the
    // screen, which covers any window on it.
    if (request.paths.size() == 1 && request.urls.isEmpty() && request.standardInputFile.isEmpty()
        && QFileInfo(request.paths.first()).isFile()) {
        ImageLoader::setColorManagement(Settings::colorManaged.value()); // as the window will
        MainWindow::applyColorVision();
        if (const QScreen *screen = QGuiApplication::primaryScreen()) {
            ImageLoader::decodeAhead(request.paths.first(),
                                     ImagePipeline::boundFor((QSizeF(screen->size()) * screen->devicePixelRatio()).toSize()));
        }
    }

    MainWindow window;
    QLocalServer server;
    if (handOverAllowed && handover == Handover::NoneRunning)
        listen(server);
    window.show();

    const bool asked = !request.paths.isEmpty() || !request.urls.isEmpty() || !request.standardInputFile.isEmpty();
    bool restored = false;
    if (!asked && Settings::restoreTabs.value())
        restored = window.restoreSession();
    if (!asked && !restored && Settings::reopen.value()) {
        const QString last = Settings::lastImage.value();
        if (QFileInfo::exists(last))
            request.paths << last;
    }
    window.openRequest(request);

    return app.exec();
}
