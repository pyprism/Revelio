// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <vector>

// The real program, started as a user would start it.
class CliTest : public QObject
{
    Q_OBJECT

    static QProcessEnvironment environment(const QString &home)
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("HOME", home);
        env.insert("XDG_CONFIG_HOME", home + "/config");
        env.insert("XDG_DATA_HOME", home + "/data");
        return env;
    }

    static QByteArray png()
    {
        QImage image(32, 24, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return bytes;
    }

    // Portable data lives next to the program; on macOS, next to the .app bundle.
    static QString programFolder()
    {
        QDir dir(QFileInfo(REVELIO_EXE).absolutePath());
        if (dir.absolutePath().contains(".app/Contents/")) {
            dir.cdUp();
            dir.cdUp();
            dir.cdUp();
        }
        return dir.absolutePath();
    }

private slots:
    void helpListsTheNewOptions()
    {
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {"--help"});
        QVERIFY(process.waitForFinished(15000));
        const QString text = QString::fromUtf8(process.readAllStandardOutput());
        QVERIFY2(text.contains("--portable"), qPrintable(text));
        QVERIFY2(text.contains("standard input"), qPrintable(text));
        QVERIFY2(text.contains("captured"), qPrintable(text));
    }

    void badSortFieldIsRefused()
    {
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {"--sort", "nmae"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 2); // a usage error
        const QString error = QString::fromUtf8(process.readAllStandardError());
        QVERIFY2(error.contains("revelio: unknown sort field \"nmae\". Did you mean \"name\"?"), qPrintable(error));
        QVERIFY2(error.contains("Valid fields"), qPrintable(error));
    }

    // Help, the version and mistakes need no display: with a platform that does not
    // exist, building the GUI would fail.
    void answersWithoutADisplay()
    {
        QTemporaryDir home;
        QProcessEnvironment env = environment(home.path());
        env.insert("QT_QPA_PLATFORM", "no-such-platform");
        env.remove("DISPLAY");
        env.remove("WAYLAND_DISPLAY");
        QProcess process;
        process.setProcessEnvironment(env);
        process.start(REVELIO_EXE, {"--help"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        const QString help = QString::fromUtf8(process.readAllStandardOutput());
        QVERIFY2(help.startsWith("Usage: revelio"), qPrintable(help));
        QVERIFY2(help.contains("Examples:"), qPrintable(help));

        process.start(REVELIO_EXE, {"--version"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        const QString version = QString::fromUtf8(process.readAllStandardOutput());
        QVERIFY2(version.startsWith("Revelio ") && version.contains("\nQt "), qPrintable(version));

        process.start(REVELIO_EXE, {"--list-formats"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        const QStringList formats = QString::fromUtf8(process.readAllStandardOutput()).remove('\r').split('\n', Qt::SkipEmptyParts);
        for (const char *format : {"png", "jpg", "dds", "psd", "hdr"})
            QVERIFY2(formats.contains(QString::fromLatin1(format)), qPrintable(formats.join(' ')));

        process.start(REVELIO_EXE, {"--fulscreen", "a.png"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 2);
        const QString error = QString::fromUtf8(process.readAllStandardError());
        QVERIFY2(error.contains("revelio: unknown option --fulscreen."), qPrintable(error));
        QVERIFY2(error.contains("Did you mean --fullscreen?"), qPrintable(error));
    }

    void missingFilesAreReported()
    {
        QTemporaryDir home;
        QProcessEnvironment env = environment(home.path());
        env.insert("QT_FORCE_STDERR_LOGGING", "1"); // as if stderr were a terminal
        QProcess process;
        process.setProcessEnvironment(env);
        // Nothing to open: no window, and a failure.
        process.start(REVELIO_EXE, {home.filePath("missing.png")});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 1);
        QVERIFY(QString::fromUtf8(process.readAllStandardError()).contains("missing.png: no such file"));
        // Without a display as well.
        QProcessEnvironment headless = env;
        headless.insert("QT_QPA_PLATFORM", "no-such-platform");
        process.setProcessEnvironment(headless);
        process.start(REVELIO_EXE, {home.filePath("missing.png")});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 1);
        process.setProcessEnvironment(env);

        // Something else to open: a warning, and the window.
        QFile image(home.filePath("a.png"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.write(png());
        image.close();
        process.start(REVELIO_EXE, {home.filePath("missing.png"), image.fileName()});
        QVERIFY(!process.waitForFinished(2500));
        QCOMPARE(process.state(), QProcess::Running);
        process.kill();
        process.waitForFinished(5000);
        QVERIFY(QString::fromUtf8(process.readAllStandardError()).contains("skipping"));
    }

    void standardInputThatIsNotAnImageIsRefused()
    {
#ifdef Q_OS_WIN
        QSKIP("The Windows program has no console, so standard input and error are not connected.");
#endif
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {"-"});
        QVERIFY(process.waitForStarted());
        process.write("this is plain text, not a picture");
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 1);
        QVERIFY(QString::fromUtf8(process.readAllStandardError()).contains("not an image"));
    }

    void anImageOnStandardInputIsOpened()
    {
#ifdef Q_OS_WIN
        QSKIP("The Windows program has no console, so standard input and error are not connected.");
#endif
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {"-"});
        QVERIFY(process.waitForStarted());
        process.write(png());
        process.closeWriteChannel();
        // It keeps running as a viewer would; leaving at once would mean an error.
        QVERIFY(!process.waitForFinished(2500));
        QCOMPARE(process.state(), QProcess::Running);
        process.kill();
        process.waitForFinished(5000);
    }

    void anExtraFormatOnStandardInputIsOpened()
    {
#ifdef Q_OS_WIN
        QSKIP("The Windows program has no console, so standard input and error are not connected.");
#endif
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {"-"});
        QVERIFY(process.waitForStarted());
        // A 3 x 2 Radiance HDR picture, which Qt itself cannot read.
        process.write("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 3\n" + QByteArray(24, char(128)));
        process.closeWriteChannel();
        QVERIFY(!process.waitForFinished(2500));
        QCOMPARE(process.state(), QProcess::Running);
        process.kill();
        process.waitForFinished(5000);
    }

    void portableModeKeepsSettingsNextToTheProgram()
    {
        const QString folder = programFolder();
        const QString data = QDir(folder).filePath("revelio-data");
        QDir(data).removeRecursively(); // left by an earlier run
        QVERIFY(!QFileInfo::exists(data));
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {"--portable"});
        QVERIFY(process.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(data).isDir(), 10000);
        process.kill();
        process.waitForFinished(5000);
        QDir(data).removeRecursively();
    }

    // The command for terminals: revelio.com on Windows, a script in the bundle on macOS.
    void theTerminalCommandAnswers()
    {
#if defined(Q_OS_WIN)
        const QString command = QStringLiteral(REVELIO_COMMAND);
#elif defined(Q_OS_MACOS)
        const QString command = QFileInfo(REVELIO_EXE).absolutePath() + "/../Resources/revelio";
        QVERIFY2(QFileInfo(command).isExecutable(), qPrintable(command));
#else
        QSKIP("The Linux packages install the program itself as the command.");
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        QTemporaryDir home;
        QProcessEnvironment env = environment(home.path());
        env.insert("QT_QPA_PLATFORM", "no-such-platform"); // no window is needed for these
        QProcess process;
        process.setProcessEnvironment(env);
        process.start(command, {"--help"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(QString::fromUtf8(process.readAllStandardOutput()).startsWith("Usage: revelio"));
        process.start(command, {"--sort", "nmae"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 2); // passed on
        QVERIFY(QString::fromUtf8(process.readAllStandardError()).contains("Did you mean \"name\"?"));
#endif
    }

    // Explorer starts one process per selected file; they gather in one window.
    void filesOpenedTogetherFromAFileManagerShareAWindow()
    {
        QTemporaryDir home, runtime;
        QProcessEnvironment env = environment(home.path());
        env.insert("XDG_RUNTIME_DIR", runtime.path());
        std::vector<std::unique_ptr<QProcess>> processes;
        for (const char *name : {"a.png", "b.png", "c.png"}) {
            QFile image(home.filePath(QString::fromLatin1(name)));
            QVERIFY(image.open(QIODevice::WriteOnly));
            image.write(png());
            image.close();
            auto process = std::make_unique<QProcess>();
            process->setProcessEnvironment(env);
            process->start(REVELIO_EXE, {"--gather", image.fileName()});
            processes.push_back(std::move(process));
        }
        auto running = [&processes] {
            int count = 0;
            for (const auto &process : processes)
                count += process->state() == QProcess::Running ? 1 : 0;
            return count;
        };
        QTRY_COMPARE_WITH_TIMEOUT(running(), 1, 15000);
        QTest::qWait(1000); // and it stays: the one window
        QCOMPARE(running(), 1);
        for (const auto &process : processes) {
            if (process->state() == QProcess::Running) {
                process->kill();
                process->waitForFinished(5000);
            } else {
                QCOMPARE(process->exitStatus(), QProcess::NormalExit);
                QCOMPARE(process->exitCode(), 0);
            }
        }
    }

    // A newcomer is told that the first one has its files, so that none is lost.
    void theFirstOneAnswersTheFilesItGathers()
    {
#ifdef Q_OS_WIN
        QSKIP("Windows names the pipe from the profile folder, not from HOME: checked on other systems.");
#endif
        QTemporaryDir home, runtime;
        QProcessEnvironment env = environment(home.path());
        env.insert("XDG_RUNTIME_DIR", runtime.path());
        QFile image(home.filePath("a.png"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.write(png());
        image.close();
        QProcess leader;
        leader.setProcessEnvironment(env);
        leader.start(REVELIO_EXE, {"--gather", image.fileName()});
        QVERIFY(leader.waitForStarted(10000));
        QString name = QStringLiteral("revelio-gather-%1").arg(qHash(home.path(), size_t(0)));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        name = runtime.filePath(name);
#endif
        QLocalSocket socket;
        QTRY_VERIFY_WITH_TIMEOUT((socket.connectToServer(name), socket.waitForConnected(200)), 10000);
        socket.write(QJsonDocument(QJsonArray{home.filePath("b.png")}).toJson(QJsonDocument::Compact) + '\n');
        socket.flush();
        QVERIFY(socket.waitForReadyRead(3000));
        QCOMPARE(socket.read(1), QByteArray("1"));
        leader.kill();
        leader.waitForFinished(5000);
    }

    void theFirstOneStillTakesFilesThatComeLater()
    {
#ifdef Q_OS_WIN
        QSKIP("Windows names the pipe from the profile folder, not from HOME: checked on other systems.");
#endif
        // The first one shows its window at once and goes on listening for a while, so a
        // process started late (Explorer on a slow machine) still joins it.
        QTemporaryDir home, runtime;
        QProcessEnvironment env = environment(home.path());
        env.insert("XDG_RUNTIME_DIR", runtime.path());
        QFile image(home.filePath("a.png"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.write(png());
        image.close();
        QProcess leader;
        leader.setProcessEnvironment(env);
        leader.start(REVELIO_EXE, {"--gather", image.fileName()});
        QVERIFY(leader.waitForStarted(10000));
        QString name = QStringLiteral("revelio-gather-%1").arg(qHash(home.path(), size_t(0)));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        name = runtime.filePath(name);
#endif
        QLocalSocket first;
        QTRY_VERIFY_WITH_TIMEOUT((first.connectToServer(name), first.waitForConnected(200)), 10000);
        first.abort();
        QTest::qWait(1000); // far beyond the old quiet period of 250 ms
        QLocalSocket late;
        late.connectToServer(name);
        QVERIFY(late.waitForConnected(2000));
        late.write(QJsonDocument(QJsonArray{home.filePath("b.png")}).toJson(QJsonDocument::Compact) + '\n');
        late.flush();
        QVERIFY(late.waitForReadyRead(3000));
        QCOMPARE(late.read(1), QByteArray("1"));
        QCOMPARE(leader.state(), QProcess::Running);
        leader.kill();
        leader.waitForFinished(5000);
    }

    void singleInstanceListensInThePrivateRuntimeFolder()
    {
#if !defined(Q_OS_UNIX) || defined(Q_OS_MACOS)
        QSKIP("The runtime folder is where Linux and the BSDs keep the socket.");
#else
        QTemporaryDir home, runtime; // QTemporaryDir is created with 0700, as a runtime folder must be
        QVERIFY(QDir().mkpath(home.filePath("config/Revelio")));
        QFile config(home.filePath("config/Revelio/Revelio.conf"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("[session]\nsingleInstance=true\n");
        config.close();
        QProcessEnvironment env = environment(home.path());
        env.insert("XDG_RUNTIME_DIR", runtime.path());

        QProcess first;
        first.setProcessEnvironment(env);
        first.start(REVELIO_EXE, {});
        QVERIFY(first.waitForStarted());
        auto sockets = [&] { return QDir(runtime.path()).entryList({"revelio-*"}, QDir::System | QDir::Files); };
        QTRY_VERIFY_WITH_TIMEOUT(!sockets().isEmpty(), 10000);

        // A second start hands its file to the first and leaves.
        QFile image(home.filePath("a.png"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.write(png());
        image.close();
        QProcess second;
        second.setProcessEnvironment(env);
        second.start(REVELIO_EXE, {image.fileName()});
        QVERIFY(second.waitForFinished(10000));
        QCOMPARE(second.exitCode(), 0);
        QCOMPARE(first.state(), QProcess::Running);

        // An image on standard input lives only as long as its own process: it is not
        // handed over, and that process keeps its own window.
        QProcess piped;
        piped.setProcessEnvironment(env);
        piped.start(REVELIO_EXE, {"-"});
        QVERIFY(piped.waitForStarted());
        piped.write(png());
        piped.closeWriteChannel();
        QVERIFY(!piped.waitForFinished(2500));
        QCOMPARE(piped.state(), QProcess::Running);
        piped.kill();
        piped.waitForFinished(5000);
        QVERIFY(!sockets().isEmpty()); // the first window's socket is still there

        first.kill();
        first.waitForFinished(5000);
#endif
    }

    void aMarkerFileTurnsOnPortableMode()
    {
        const QString folder = programFolder();
        const QString marker = QDir(folder).filePath("revelio.portable");
        const QString data = QDir(folder).filePath("revelio-data");
        QDir(data).removeRecursively();
        QVERIFY(!QFileInfo::exists(data));
        QFile file(marker);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QTemporaryDir home;
        QProcess process;
        process.setProcessEnvironment(environment(home.path()));
        process.start(REVELIO_EXE, {});
        QVERIFY(process.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(data).isDir(), 10000);
        process.kill();
        process.waitForFinished(5000);
        QFile::remove(marker);
        QDir(data).removeRecursively();
    }
};

QTEST_MAIN(CliTest)
#include "tst_cli.moc"
