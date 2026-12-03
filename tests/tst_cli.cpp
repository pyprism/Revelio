// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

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
        process.start(REVELIO_EXE, {"--sort", "bogus"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 1);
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
