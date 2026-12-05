// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "batch.h"
#include "dialogs.h"
#include "imagefilter.h"
#include "imageloader.h"
#include "imageview.h"
#include "mainwindow.h"
#include "metadata.h"
#include "playlist.h"
#include "tools.h"

#include <QAbstractButton>
#include <QAccessible>
#include <QAction>
#include <QComboBox>
#include <QDateEdit>
#include <QDockWidget>
#include <QHeaderView>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QTest>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>

// Damaged input must never crash or hang, and the interface must be usable with
// assistive technology.
class RobustTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    static QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    // Names an assistive technology would announce.
    static QString accessibleName(QWidget *widget)
    {
        QAccessibleInterface *interface = QAccessible::queryAccessibleInterface(widget);
        return interface ? interface->text(QAccessible::Name) : QString();
    }

    // Every control that takes input or shows a list must be named.
    static QStringList unnamed(QWidget *root)
    {
        QStringList missing;
        auto check = [&](QWidget *widget, const char *kind) {
            if (!widget->isVisibleTo(root) && !qobject_cast<QDialog *>(root))
                return;
            // Qt's own parts (header views, inner line edits, corner buttons) are
            // named through the control that owns them.
            if (widget->objectName().startsWith(QLatin1String("qt_"))
                || qobject_cast<QHeaderView *>(widget)
                || QByteArray(widget->metaObject()->className()) == "QComboBoxListView")
                return;
            if (accessibleName(widget).trimmed().isEmpty())
                missing << QStringLiteral("%1 %2 (%3 in %4)").arg(QLatin1String(kind), widget->objectName(),
                                                                  QLatin1String(widget->metaObject()->className()),
                                                                  QLatin1String(widget->parentWidget() ? widget->parentWidget()->metaObject()->className() : ""));
        };
        for (auto *w : root->findChildren<QLineEdit *>())
            if (!w->parentWidget() || !qobject_cast<QAbstractSpinBox *>(w->parentWidget()))
                check(w, "line edit");
        for (auto *w : root->findChildren<QAbstractSpinBox *>()) check(w, "spin box");
        for (auto *w : root->findChildren<QComboBox *>()) check(w, "combo box");
        for (auto *w : root->findChildren<QSlider *>()) check(w, "slider");
        for (auto *w : root->findChildren<QAbstractItemView *>()) check(w, "list");
        for (auto *w : root->findChildren<QPlainTextEdit *>()) check(w, "text");
        for (auto *w : root->findChildren<QAbstractButton *>()) {
            if (w->objectName().startsWith(QLatin1String("qt_")))
                continue;
            // The clear button of a search box is named by the box.
            if (qobject_cast<QLineEdit *>(w->parentWidget()))
                continue;
            // The corner button of a table (select all) belongs to the table.
            if (qobject_cast<QAbstractItemView *>(w->parentWidget()))
                continue;
            if (w->text().isEmpty() && w->accessibleName().isEmpty())
                missing << QStringLiteral("button %1").arg(w->objectName());
        }
        return missing;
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
    }

    void init() { QSettings().clear(); }

    // A reproducible stand-in for a fuzzer: cut files short and flip bytes.
    void damagedFilesNeverCrashTheDecoders()
    {
        const QStringList fixtures{"orient6.jpg", "exif.jpg", "anim.gif", "anim.webp", "pages.tiff",
                                   "static.gif", "shape.svg", "orient3.jpg"};
        QTemporaryDir dir;
        QImage png(64, 48, QImage::Format_ARGB32);
        png.fill(QColor(10, 200, 90, 180));
        QVERIFY(png.save(dir.filePath("generated.png")));
        QStringList sources{dir.filePath("generated.png")};
        for (const QString &name : fixtures)
            sources << QStringLiteral(TEST_DATA_DIR "/") + name;

        // Damaged files make the image plugins complain; that is expected here.
        const QtMessageHandler previous = qInstallMessageHandler(
            [](QtMsgType, const QMessageLogContext &, const QString &) {});
        auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });

        QRandomGenerator random(20240601); // fixed seed: the same files every run
        int variant = 0, decoded = 0;
        QElapsedTimer slowest;
        qint64 longest = 0;
        for (const QString &source : std::as_const(sources)) {
            const QByteArray original = read(source);
            QVERIFY2(!original.isEmpty(), qPrintable(source));
            for (int i = 0; i < 40; ++i, ++variant) {
                QByteArray data = original;
                if (i % 2 == 0) {
                    data.truncate(int(random.bounded(quint32(data.size()))));
                } else {
                    const int flips = 1 + int(random.bounded(8u));
                    for (int f = 0; f < flips; ++f)
                        data[int(random.bounded(quint32(data.size())))] = char(random.bounded(256u));
                }
                const QString file = dir.filePath(QStringLiteral("v%1.%2").arg(variant).arg(QFileInfo(source).suffix()));
                QFile out(file);
                QVERIFY(out.open(QIODevice::WriteOnly));
                out.write(data);
                out.close();

                slowest.start();
                const LoadResult small = ImageLoader::decode(file, QSize(200, 200), 0, true);
                const LoadResult full = ImageLoader::decode(file, QSize(), 0, false);
                (void)readExifSummary(file);
                (void)gpsPosition(file);
                (void)Playlist::isSupported(file);
                if (!small.image.isNull())
                    (void)Duplicates::differenceHash(small.image);
                decoded += !small.image.isNull() || !full.image.isNull();
                // Either a picture or an explanation, never silence.
                QVERIFY2(!small.image.isNull() || small.svg || !small.error.isEmpty(), qPrintable(file));
                longest = qMax(longest, slowest.elapsed());
            }
        }
        QVERIFY(variant >= 300);
        QVERIFY2(longest < 5000, qPrintable(QString::number(longest)));
        qInfo("%d damaged files tried, %d still gave a picture, slowest %lld ms", variant, decoded, longest);
    }

    void emptyAndOddFilesAreReported()
    {
        QTemporaryDir dir;
        QFile empty(dir.filePath("empty.png"));
        QVERIFY(empty.open(QIODevice::WriteOnly));
        empty.close();
        const LoadResult result = ImageLoader::decode(empty.fileName(), QSize(100, 100), 0, true);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(ImageLoader::decode(dir.filePath("nothing.png")).error.size() > 0);
        QVERIFY(ImageLoader::decode(dir.path()).error.size() > 0); // a folder
        QVERIFY(!readExifSummary(dir.filePath("nothing.png")).hasGps);
    }

    void filtersAndConversionSurviveBadFiles()
    {
        QTemporaryDir dir;
        QFile bad(dir.filePath("bad.jpg"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write(QByteArray(1000, '\xff'));
        bad.close();
        ImageFilter f;
        f.minWidth = 10;
        f.camera = "x";
        QVERIFY(!f.matches(bad.fileName()));
        Batch::ConvertOptions options;
        options.folder = dir.filePath("out");
        QVERIFY(!Batch::convert(bad.fileName(), options).isEmpty());
    }

    // ------------------------------------------------------------ accessibility

    void mainWindowControlsHaveNames()
    {
        MainWindow window;
        window.resize(900, 600);
        window.show();
        // Every menu entry and toolbar button says what it does.
        const auto actions = window.findChildren<QAction *>();
        QStringList nameless;
        for (QAction *action : actions) {
            if (action->isSeparator() || action->menu() || action->objectName().startsWith(QLatin1String("_q_")))
                continue;
            if (action->text().remove('&').trimmed().isEmpty())
                nameless << action->objectName();
        }
        QVERIFY2(nameless.isEmpty(), qPrintable(nameless.join(", ")));
        // The floating controls: every button has a tooltip and a name.
        for (QToolButton *button : window.findChild<QWidget *>(QStringLiteral("controls"))->findChildren<QToolButton *>()) {
            QVERIFY2(!button->toolTip().isEmpty(), qPrintable(button->objectName()));
            QVERIFY2(!button->accessibleName().isEmpty(), qPrintable(button->objectName()));
        }
        for (QDockWidget *dock : window.findChildren<QDockWidget *>())
            QVERIFY2(!dock->windowTitle().isEmpty(), qPrintable(dock->objectName()));
        QVERIFY(!window.findChild<ImageView *>()->accessibleName().isEmpty());
        // Panels: the widgets inside the docks.
        for (QDockWidget *dock : window.findChildren<QDockWidget *>()) {
            dock->show();
            const QStringList missing = unnamed(dock);
            QVERIFY2(missing.isEmpty(), qPrintable(dock->objectName() + ": " + missing.join(", ")));
        }
    }

    void dialogsHaveNamedControls()
    {
        MainWindow window; // gives the dialogs the action list they need
        const QList<QAction *> actions = window.findChildren<QAction *>();
        {
            SettingsDialog dialog(actions.mid(0, 5));
            const QStringList missing = unnamed(&dialog);
            QVERIFY2(missing.isEmpty(), qPrintable("Preferences: " + missing.join(", ")));
        }
        {
            FilterDialog dialog{ImageFilter(), false};
            const QStringList missing = unnamed(&dialog);
            QVERIFY2(missing.isEmpty(), qPrintable("Filter: " + missing.join(", ")));
        }
        {
            ConvertDialog dialog(QDir::tempPath());
            const QStringList missing = unnamed(&dialog);
            QVERIFY2(missing.isEmpty(), qPrintable("Convert: " + missing.join(", ")));
        }
        {
            FormatsDialog dialog({"png"}, {}, QStringLiteral("x"));
            const QStringList missing = unnamed(&dialog);
            QVERIFY2(missing.isEmpty(), qPrintable("Formats: " + missing.join(", ")));
        }
        {
            QImage a(4, 4, QImage::Format_RGB32);
            a.fill(Qt::red);
            OverlayDialog dialog(a, "a", a, "b");
            const QStringList missing = unnamed(&dialog);
            QVERIFY2(missing.isEmpty(), qPrintable("Overlay: " + missing.join(", ")));
        }
        {
            CompareDialog dialog(QStringLiteral(TEST_DATA_DIR "/exif.jpg"),
                                 QStringLiteral(TEST_DATA_DIR "/orient1.jpg"));
            const QStringList missing = unnamed(&dialog);
            QVERIFY2(missing.isEmpty(), qPrintable("Compare: " + missing.join(", ")));
        }
    }

    void everythingCanBeReachedByKeyboard()
    {
        // Each command that has a default key has a different one: two commands on one
        // key would leave one of them unreachable without the mouse.
        MainWindow window;
        QHash<QString, QString> owners;
        QStringList clashes;
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->property("defaults").isNull())
                continue;
            for (const QKeySequence &key : action->shortcuts()) {
                const QString text = key.toString(QKeySequence::PortableText);
                if (owners.contains(text) && owners.value(text) != action->objectName())
                    clashes << QStringLiteral("%1: %2 and %3").arg(text, owners.value(text), action->objectName());
                owners.insert(text, action->objectName());
            }
        }
        QVERIFY2(clashes.isEmpty(), qPrintable(clashes.join("; ")));
        // The command search lists everything with a name, so nothing needs the mouse.
        QVERIFY(window.findChild<QAction *>("commands"));
    }
};

QTEST_MAIN(RobustTest)
#include "tst_robust.moc"
