// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "clitool.h"
#include "commandline.h"
#include "imageview.h"
#include "mainwindow.h"

#include <QAction>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileOpenEvent>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMimeData>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace CommandLine;

// What the command line asks for, and what the window does with it.
class CommandLineTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;
    QTemporaryDir m_dir; // one/a.png, one/b.png, two/c.png, loose.png

    static Result run(const QStringList &arguments)
    {
        return parse(QStringList{QStringLiteral("revelio")} + arguments, QDir::currentPath());
    }
    static QString here(const QString &path) { return QDir::cleanPath(QDir::current().absoluteFilePath(path)); }
    QString file(const QString &name) const { return m_dir.filePath(name); }

    static QString status(const MainWindow &window)
    {
        return window.statusBar()->findChild<QLabel *>(QStringLiteral("status"))->text();
    }
    static ImageView *view(const MainWindow &window) { return window.findChild<ImageView *>(); }
    static QAction *action(const MainWindow &window, const QString &text)
    {
        const auto actions = window.findChildren<QAction *>();
        for (QAction *action : actions) {
            if (action->text() == text)
                return action;
        }
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        QSettings().clear();
        QVERIFY(QDir(m_dir.path()).mkpath(QStringLiteral("one")));
        QVERIFY(QDir(m_dir.path()).mkpath(QStringLiteral("two")));
        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(Qt::green);
        for (const char *name : {"one/a.png", "one/b.png", "two/c.png", "loose.png"})
            QVERIFY(image.save(file(QString::fromLatin1(name))));
    }

    void init() { QSettings().clear(); }

    // ------------------------------------------------------------ reading

    void pathsAreMadeAbsoluteOnce()
    {
        const Result result = run({"a.png", "dir/", "./a.png"});
        QCOMPARE(result.action, Action::Run);
        QCOMPARE(result.request.paths, QStringList({here("a.png"), here("dir")}));
        QVERIFY(result.warnings.isEmpty());
        QCOMPARE(result.request.view, View::Saved);
        QVERIFY(!result.request.slideshow);
        QVERIFY(!result.request.sort);
    }

    void shortAndLongOptions()
    {
        Result result = run({"-f", "-r", "-n", "--descending", "--no-preload", "--portable"});
        QCOMPARE(result.action, Action::Run);
        QVERIFY(result.request.fullScreen);
        QVERIFY(result.request.recursive);
        QVERIFY(result.request.newWindow);
        QVERIFY(result.request.descending);
        QVERIFY(result.request.noPreload);
        QVERIFY(result.request.portable);
        result = run({"-rf", "x.png"}); // short options together
        QVERIFY(result.request.recursive);
        QVERIFY(result.request.fullScreen);
        QCOMPARE(result.request.paths, QStringList{here("x.png")});
    }

    void zoomValues_data()
    {
        QTest::addColumn<QString>("value");
        QTest::addColumn<int>("view");
        QTest::addColumn<double>("percent");
        QTest::newRow("number") << "150" << int(View::Zoom) << 150.0;
        QTest::newRow("percent sign") << "150%" << int(View::Zoom) << 150.0;
        QTest::newRow("fraction") << "12.5" << int(View::Zoom) << 12.5;
        QTest::newRow("fit") << "fit" << int(View::Fit) << 0.0;
        QTest::newRow("width") << "Width" << int(View::FitWidth) << 0.0;
        QTest::newRow("height") << "height" << int(View::FitHeight) << 0.0;
        QTest::newRow("word") << "abc" << -1 << 0.0;
        QTest::newRow("zero") << "0" << -1 << 0.0;
        QTest::newRow("too large") << "7000" << -1 << 0.0;
        QTest::newRow("negative") << "-5" << -1 << 0.0;
        QTest::newRow("not a number") << "nan" << -1 << 0.0;
    }

    void zoomValues()
    {
        QFETCH(QString, value);
        QFETCH(int, view);
        QFETCH(double, percent);
        const Result result = run({QStringLiteral("--zoom=") + value});
        if (view < 0) {
            QCOMPARE(result.action, Action::Error);
            QVERIFY2(result.error.contains("invalid zoom"), qPrintable(result.error));
            QVERIFY(result.hint.contains("6400"));
            return;
        }
        QCOMPARE(result.action, Action::Run);
        QCOMPARE(int(result.request.view), view);
        QCOMPARE(result.request.zoomPercent, percent);
        QCOMPARE(run({"-z", value}).request.view, View(view)); // the short form
    }

    void fitIsTheZoomOfEarlierVersions()
    {
        QCOMPARE(run({"--fit"}).request.view, View::Fit);
        QCOMPARE(run({"--fit", "--zoom", "fit"}).request.view, View::Fit);
        const Result both = run({"--fit", "--zoom", "150"});
        QCOMPARE(both.action, Action::Error);
        QVERIFY2(both.error.contains("cannot be used together"), qPrintable(both.error));
    }

    void slideshowOptions()
    {
        Result result = run({"-s"});
        QVERIFY(result.request.slideshow);
        QCOMPARE(result.request.intervalMs, 0);
        result = run({"-t", "0.5"}); // an interval asks for a slideshow
        QVERIFY(result.request.slideshow);
        QCOMPARE(result.request.intervalMs, 500);
        result = run({"--slideshow-interval", "3"}); // the earlier spelling
        QVERIFY(result.request.slideshow);
        QCOMPARE(result.request.intervalMs, 3000);
        result = run({"--shuffle"});
        QVERIFY(result.request.slideshow);
        QVERIFY(result.request.shuffle);
        for (const char *bad : {"0.1", "x", "4000", ""}) {
            result = run({QStringLiteral("--interval=") + QString::fromLatin1(bad)});
            QCOMPARE(result.action, Action::Error);
            QVERIFY2(result.error.contains("invalid interval"), qPrintable(result.error));
        }
    }

    void sortFields()
    {
        QCOMPARE(*run({"--sort", "captured"}).request.sort, SortKey::Captured);
        QCOMPARE(*run({"--sort", "Dimensions"}).request.sort, SortKey::Dimensions);
        QCOMPARE(*run({"--sort", "date"}).request.sort, SortKey::Modified);
        QCOMPARE(*run({"--sort", "taken"}).request.sort, SortKey::Captured);
        const Result typo = run({"--sort", "nmae"});
        QCOMPARE(typo.action, Action::Error);
        QVERIFY2(typo.error.contains("Did you mean \"name\""), qPrintable(typo.error));
        QVERIFY(typo.hint.contains("Valid fields"));
        const Result unknown = run({"--sort", "colour"});
        QCOMPARE(unknown.action, Action::Error);
        QVERIFY(!unknown.error.contains("Did you mean"));
    }

    void mistakesAreExplained()
    {
        Result result = run({"--fulscreen"});
        QCOMPARE(result.action, Action::Error);
        QCOMPARE(result.error, QStringLiteral("unknown option --fulscreen."));
        QCOMPARE(result.hint, QStringLiteral("Did you mean --fullscreen?"));
        result = run({"--full"});
        QCOMPARE(result.hint, QStringLiteral("Did you mean --fullscreen?"));
        result = run({"-fullscreen"});
        QCOMPARE(result.action, Action::Error);
        QVERIFY2(result.hint.contains("two dashes: --fullscreen"), qPrintable(result.hint));
        result = run({"--completely-unknown"});
        QVERIFY(result.hint.contains("revelio --help"));
        result = run({"-x"});
        QCOMPARE(result.error, QStringLiteral("unknown option -x."));
        result = run({"a.png", "--zoom"});
        QCOMPARE(result.action, Action::Error);
        QVERIFY2(result.error.contains("--zoom"), qPrintable(result.error));
        QVERIFY(result.error.at(0).isLower());
    }

    void helpAndVersion()
    {
        QCOMPARE(run({"-h"}).action, Action::Help);
        QCOMPARE(run({"--help"}).action, Action::Help);
        QCOMPARE(run({"--help-all"}).action, Action::Help);
        QCOMPARE(run({"-v"}).action, Action::Version);
        QCOMPARE(run({"--version"}).action, Action::Version);
        QCOMPARE(run({"--list-formats"}).action, Action::ListFormats);
        const QString help = helpText();
        for (const QString &name : optionNames()) {
            QVERIFY2(help.contains(QStringLiteral("--") + name), qPrintable(name));
            // A name Qt reads itself would never reach Revelio.
            bool takesValue = false;
            QVERIFY2(!isQtOption(QStringLiteral("--") + name, &takesValue), qPrintable(name));
        }
        QVERIFY(run({"--gather", "a.png"}).request.gather);
        QVERIFY(!Request::fromJson(run({"--gather", "a.png"}).request.toJson())->gather); // never handed on
        for (const QString &hidden : {"--fit", "--slideshow-interval", "--folder", "--gather"})
            QVERIFY2(!help.contains(hidden + QLatin1Char(' ')), qPrintable(hidden));
        QVERIFY(help.contains("Examples:"));
    }

    // The manual page, completions and README name every option there is.
    void documentationNamesEveryOption()
    {
        const QDir root(QStringLiteral(TEST_DATA_DIR "/../.."));
        auto read = [&root](const QString &name) {
            QFile file(root.filePath(name));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        const QString bash = read("packaging/completions/revelio.bash");
        const QString zsh = read("packaging/completions/_revelio");
        const QString fish = read("packaging/completions/revelio.fish");
        const QString manual = read("packaging/revelio.1");
        const QString readme = read("README.md");
        QVERIFY(!bash.isEmpty() && !zsh.isEmpty() && !fish.isEmpty() && !manual.isEmpty() && !readme.isEmpty());
        for (const QString &name : optionNames()) {
            QVERIFY2(bash.contains("--" + name), qPrintable("bash: " + name));
            QVERIFY2(zsh.contains("--" + name), qPrintable("zsh: " + name));
            QVERIFY2(fish.contains("-l " + name), qPrintable("fish: " + name));
            QVERIFY2(manual.contains("\\-\\-" + name), qPrintable("manual: " + name));
            QVERIFY2(readme.contains("`--" + name), qPrintable("README: " + name));
        }
    }

    void qtOptionsAreLeftToQt()
    {
        QCOMPARE(run({"-style", "fusion", "a.png"}).request.paths, QStringList{here("a.png")});
        QCOMPARE(run({"--platform", "offscreen", "-reverse", "b.png"}).request.paths, QStringList{here("b.png")});
        const Result attached = run({"-style=fusion"});
        QCOMPARE(attached.action, Action::Run);
        QVERIFY(attached.request.paths.isEmpty());
        // After "--" everything is a file.
        QCOMPARE(run({"--", "-style"}).request.paths, QStringList{here("-style")});
    }

    void standardInputAndAddresses()
    {
        const Result result = run({"-", "https://example.com/a.png", "HTTP://example.org/b.png",
                                   QUrl::fromLocalFile(file("loose.png")).toString()});
        QCOMPARE(result.action, Action::Run);
        QVERIFY(result.request.standardInput);
        QCOMPARE(result.request.urls, QStringList{"https://example.com/a.png"});
        QCOMPARE(result.warnings.size(), 1); // one download at a time, and it says so
        QVERIFY(result.warnings.constFirst().contains("HTTP://example.org/b.png"));
        QCOMPARE(result.request.paths, QStringList{QDir::cleanPath(file("loose.png"))});
    }

    void folderOptionAddsToTheOthers()
    {
        QCOMPARE(run({"--folder", "x", "y.png"}).request.paths, QStringList({here("x"), here("y.png")}));
    }

    void requestTravelsAsJson()
    {
        Request request;
        request.paths = QStringList{file("one"), file("loose.png")};
        request.urls = QStringList{"https://example.com/a.png"};
        request.standardInputFile = file("loose.png");
        request.fullScreen = request.slideshow = request.shuffle = true;
        request.intervalMs = 1500;
        request.view = View::Zoom;
        request.zoomPercent = 250;
        request.sort = SortKey::Size;
        request.descending = request.recursive = request.noPreload = true;
        const std::optional<Request> back = Request::fromJson(request.toJson());
        QVERIFY(back);
        QCOMPARE(back->paths, request.paths);
        QCOMPARE(back->urls, request.urls);
        QVERIFY(back->standardInputFile.isEmpty()); // it belongs to the process that read it
        QVERIFY(back->fullScreen && back->slideshow && back->shuffle);
        QCOMPARE(back->intervalMs, 1500);
        QCOMPARE(back->view, View::Zoom);
        QCOMPARE(back->zoomPercent, 250.0);
        QCOMPARE(*back->sort, SortKey::Size);
        QVERIFY(back->descending && back->recursive && back->noPreload);

        QJsonObject broken = request.toJson();
        broken[QStringLiteral("view")] = 99;
        QVERIFY(!Request::fromJson(broken));
        QVERIFY(!Request::fromJson(QJsonObject()));
        QJsonObject relative = request.toJson();
        relative[QStringLiteral("paths")] = QJsonArray{QStringLiteral("relative.png")};
        QVERIFY(Request::fromJson(relative)->paths.isEmpty());
    }

    // ------------------------------------------------------------ the terminal command

    void anAppImageInstallsItsCommandInTheHomeFolder()
    {
#ifndef Q_OS_LINUX
        QVERIFY(CommandLineTool::target().isEmpty()); // tests do not run from an app bundle
#else
        QTemporaryDir home;
        const QByteArray oldHome = qgetenv("HOME"), oldImage = qgetenv("APPIMAGE");
        const auto restore = qScopeGuard([&] {
            qputenv("HOME", oldHome);
            if (oldImage.isNull())
                qunsetenv("APPIMAGE");
            else
                qputenv("APPIMAGE", oldImage);
        });
        const QByteArray oldDir = qgetenv("APPDIR");
        const auto restoreDir = qScopeGuard([&] {
            if (oldDir.isNull())
                qunsetenv("APPDIR");
            else
                qputenv("APPDIR", oldDir);
        });
        qputenv("HOME", QFile::encodeName(home.path()));
        qunsetenv("APPIMAGE");
        qputenv("APPDIR", QFile::encodeName(QCoreApplication::applicationDirPath())); // this program runs inside it
        QVERIFY(CommandLineTool::target().isEmpty()); // a package already installed the command
        auto appImage = [&home](const QString &name) {
            QFile file(home.filePath(name));
            if (!file.open(QIODevice::WriteOnly))
                return QString();
            return file.fileName();
        };
        qputenv("APPIMAGE", QFile::encodeName(appImage("Revelio.AppImage")));
        QCOMPARE(CommandLineTool::link(), home.path() + "/.local/bin/revelio");
        QVERIFY(!CommandLineTool::isInstalled());
        QCOMPARE(CommandLineTool::install(), QString());
        QVERIFY(CommandLineTool::isInstalled());
        QCOMPARE(QFileInfo(CommandLineTool::link()).symLinkTarget(), home.filePath("Revelio.AppImage"));

        // A newer copy elsewhere takes the link over.
        qputenv("APPIMAGE", QFile::encodeName(appImage("Newer.AppImage")));
        QVERIFY(!CommandLineTool::isInstalled());
        QCOMPARE(CommandLineTool::install(), QString());
        QVERIFY(CommandLineTool::isInstalled());

        // A command of the user's own is left alone.
        QVERIFY(QFile::remove(CommandLineTool::link()));
        QFile own(CommandLineTool::link());
        QVERIFY(own.open(QIODevice::WriteOnly));
        own.write("#!/bin/sh\n");
        own.close();
        QVERIFY(CommandLineTool::install().contains("left alone"));
        QVERIFY(!QFileInfo(CommandLineTool::link()).isSymLink());
#endif
    }


    void anotherProgramsLinkIsNotReplaced()
    {
#ifdef Q_OS_WIN
        QSKIP("Windows has no command link to replace; the installer handles it.");
#endif
        QTemporaryDir dir;
        QFile revelio(dir.filePath("Revelio-1.AppImage"));
        QVERIFY(revelio.open(QIODevice::WriteOnly));
        revelio.close();
        QFile other(dir.filePath("othertool"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.close();
        const QString to = dir.filePath("bin/revelio");
        // Nothing there: made, and no temporary link is left behind.
        bool notCreated = true;
        QCOMPARE(CommandLineTool::install(revelio.fileName(), to, &notCreated), QString());
        QVERIFY(!notCreated);
        QCOMPARE(QFileInfo(to).symLinkTarget(), revelio.fileName());
        QVERIFY(!QFileInfo::exists(to + ".new") && !QFileInfo(to + ".new").isSymLink());
        // An earlier Revelio is replaced.
        QFile newer(dir.filePath("Revelio-2.AppImage"));
        QVERIFY(newer.open(QIODevice::WriteOnly));
        newer.close();
        QCOMPARE(CommandLineTool::install(newer.fileName(), to), QString());
        QCOMPARE(QFileInfo(to).symLinkTarget(), newer.fileName());
        // A link to some other program stays, and the message says where it leads.
        QVERIFY(QFile::remove(to));
        QVERIFY(QFile::link(other.fileName(), to));
        const QString message = CommandLineTool::install(revelio.fileName(), to);
        QVERIFY2(message.contains(other.fileName()), qPrintable(message));
        QCOMPARE(QFileInfo(to).symLinkTarget(), other.fileName());
        // A file of its own stays too.
        QVERIFY(QFile::remove(to));
        QFile own(to);
        QVERIFY(own.open(QIODevice::WriteOnly));
        own.close();
        QVERIFY(CommandLineTool::install(revelio.fileName(), to).contains("left alone"));
        QVERIFY(!QFileInfo(to).isSymLink());
    }

    void anAppImageOfAnotherProgramIsNotOurCommand()
    {
#ifdef Q_OS_LINUX
        QTemporaryDir home;
        QFile image(home.filePath("Other.AppImage"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.close();
        const QByteArray oldImage = qgetenv("APPIMAGE"), oldDir = qgetenv("APPDIR");
        const auto restore = qScopeGuard([&] {
            oldImage.isNull() ? qunsetenv("APPIMAGE") : qputenv("APPIMAGE", oldImage);
            oldDir.isNull() ? qunsetenv("APPDIR") : qputenv("APPDIR", oldDir);
        });
        qputenv("APPIMAGE", QFile::encodeName(image.fileName()));
        qputenv("APPDIR", QFile::encodeName(home.path())); // some other AppImage's folder
        QVERIFY(CommandLineTool::target().isEmpty()); // this program is not inside it
        qunsetenv("APPDIR");
        QVERIFY(CommandLineTool::target().isEmpty());
#else
        QSKIP("AppImages are for Linux");
#endif
    }

    // ------------------------------------------------------------ the window

    void severalFoldersOpenInTabs()
    {
        MainWindow window;
        window.show();
        Request request;
        request.paths = QStringList{file("loose.png"), file("one"), file("two")};
        window.openRequest(request);
        QCOMPARE(window.tabCount(), 3);
        QCOMPARE(window.currentTab(), 0); // back to the first
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("loose.png - Revelio"));
        window.close();
    }

    void filesGivenTogetherAreSortedOnlyWhenAsked()
    {
        Request request;
        request.paths = QStringList{file("two/c.png"), file("one/b.png"), file("one/a.png")};
        {
            MainWindow window;
            window.show();
            window.openRequest(request);
            QTRY_COMPARE(window.windowTitle(), QStringLiteral("c.png - Revelio")); // as given
            window.close();
        }
        request.sort = SortKey::Name;
        MainWindow window;
        window.show();
        window.openRequest(request);
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("a.png - Revelio"));
        window.close();
        QVERIFY(!QSettings().contains("sort/key")); // for this run only
    }

    void zoomAppliesToEveryImage()
    {
        MainWindow window;
        window.resize(600, 400);
        window.show();
        Request request;
        request.paths = QStringList{file("one")};
        request.view = View::Zoom;
        request.zoomPercent = 150;
        window.openRequest(request);
        QTRY_COMPARE(status(window), QStringLiteral("1 of 2   150%"));
        action(window, "&Next")->trigger();
        QTRY_COMPARE(status(window), QStringLiteral("2 of 2   150%"));
        window.close();
        QVERIFY(!QSettings().contains("view/zoom")); // for this run only
    }

    void descendingIsForThisRunOnly()
    {
        MainWindow window;
        window.show();
        Request request;
        request.paths = QStringList{file("one")};
        request.sort = SortKey::Name;
        request.descending = true;
        window.openRequest(request);
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("b.png - Revelio"));
        QVERIFY(action(window, "Descending")->isChecked());
        window.close();
        QVERIFY(!QSettings().value("sort/descending").toBool());
    }

    void slideshowStartsOnceTheFolderIsRead()
    {
        QSettings().setValue("slideshow/fullScreen", false);
        MainWindow window;
        window.show();
        Request request;
        request.paths = QStringList{file("one")};
        request.slideshow = true;
        request.intervalMs = 300;
        window.openRequest(request);
        QTRY_VERIFY(window.inSlideshow());
        QTRY_COMPARE_WITH_TIMEOUT(window.windowTitle(), QStringLiteral("b.png - Revelio"), 3000);
        window.stopSlideshow();
        window.close();
    }

    void standardInputIsShownAlone()
    {
        MainWindow window;
        window.show();
        Request request;
        request.standardInputFile = file("one/a.png"); // its folder holds b.png as well
        window.openRequest(request);
        QTRY_COMPARE(status(window), QStringLiteral("1 of 1   100%"));
        window.close();
    }

    void aRunningWindowAppliesForwardedOptions()
    {
        MainWindow window;
        window.show();
        Request request;
        request.paths = QStringList{file("one/a.png")};
        request.fullScreen = true;
        MainWindow::openFromOutside(request);
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("a.png - Revelio"));
        QTRY_VERIFY(window.isFullScreen());
        window.close();
    }

    void finderFilesArriveTogether()
    {
        MainWindow window;
        window.show();
        for (const char *name : {"one/a.png", "two/c.png"}) {
            QFileOpenEvent event(file(QString::fromLatin1(name)));
            QCoreApplication::sendEvent(qApp, &event);
        }
        QTRY_COMPARE(status(window), QStringLiteral("1 of 2   100%"));
        window.close();
    }

    void finderFilesCanOpenInANewWindow()
    {
        QSettings().setValue("session/newWindowPerOpen", true);
        MainWindow window;
        window.show();
        auto count = [] {
            int n = 0;
            for (QWidget *w : QApplication::topLevelWidgets())
                n += qobject_cast<MainWindow *>(w) && w->isVisible();
            return n;
        };
        QCOMPARE(count(), 1);
        QFileOpenEvent event(file("one/a.png"));
        QCoreApplication::sendEvent(qApp, &event);
        QTRY_COMPARE(count(), 2);
        QVERIFY(window.windowTitle() != QStringLiteral("a.png - Revelio")); // the first one is left alone
        QSettings().remove("session/newWindowPerOpen");
        for (QWidget *w : QApplication::topLevelWidgets())
            if (w != &window && qobject_cast<MainWindow *>(w))
                w->close();
        window.close();
    }

    void droppedFoldersOpenInTabs()
    {
        MainWindow window;
        window.show();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(file("one")), QUrl::fromLocalFile(file("two"))});
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &drop);
        QCOMPARE(window.tabCount(), 2);
        QTRY_COMPARE(window.windowTitle(), QStringLiteral("a.png - Revelio"));
        window.close();
    }
};

QTEST_MAIN(CommandLineTest)
#include "tst_commandline.moc"
