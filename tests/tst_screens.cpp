// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Pictures of the window in its main states, for reviewing the interface and for the
// documentation. Only with REVELIO_SCREENSHOTS set to a folder; otherwise skipped.

#include "dialogs.h"
#include "imageview.h"
#include "mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QUrl>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QLineEdit>
#include <QListWidget>
#include <QTest>

#include <functional>

class ScreensTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;
    QTemporaryDir m_dir;
    QString m_out;

    static QImage picture(QColor top, QColor bottom)
    {
        QImage image(1600, 1000, QImage::Format_RGB32);
        QPainter painter(&image);
        QLinearGradient gradient(0, 0, 0, image.height());
        gradient.setColorAt(0, top);
        gradient.setColorAt(1, bottom);
        painter.fillRect(image.rect(), gradient);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 60));
        painter.drawEllipse(QPoint(1150, 330), 140, 140);
        painter.setBrush(QColor(20, 30, 40, 160));
        painter.drawPolygon(QPolygon({QPoint(0, 1000), QPoint(520, 520), QPoint(900, 820),
                                      QPoint(1200, 600), QPoint(1600, 1000)}));
        return image;
    }

    void save(QWidget &window, const QString &name)
    {
        QTest::qWait(300); // let fades and the decode finish
        QVERIFY(window.grab().save(QDir(m_out).filePath(name + QStringLiteral(".png"))));
    }

    static void trigger(QWidget &window, const QString &id)
    {
        if (auto *action = window.findChild<QAction *>(id))
            action->trigger();
    }

private slots:
    void initTestCase()
    {
        m_out = qEnvironmentVariable("REVELIO_SCREENSHOTS");
        if (m_out.isEmpty())
            QSKIP("Set REVELIO_SCREENSHOTS to a folder to take the pictures.");
        QDir().mkpath(m_out);
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("RevelioTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RevelioTests"));
        QSettings().clear();
        QVERIFY(picture(QColor(40, 90, 160), QColor(240, 170, 90)).save(m_dir.filePath("dawn.jpg")));
        QVERIFY(picture(QColor(20, 40, 50), QColor(90, 160, 120)).save(m_dir.filePath("forest.jpg")));
        QVERIFY(picture(QColor(120, 60, 140), QColor(250, 210, 160)).save(m_dir.filePath("dusk.jpg")));
    }

    void states_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void states()
    {
        QFETCH(bool, dark);
        const QPalette original = qApp->palette();
        if (dark) {
            QPalette palette;
            palette.setColor(QPalette::Window, QColor(44, 44, 46));
            palette.setColor(QPalette::WindowText, QColor(236, 236, 238));
            palette.setColor(QPalette::Base, QColor(30, 30, 32));
            palette.setColor(QPalette::Text, QColor(236, 236, 238));
            palette.setColor(QPalette::Button, QColor(52, 52, 56));
            palette.setColor(QPalette::ButtonText, QColor(236, 236, 238));
            palette.setColor(QPalette::Highlight, QColor(10, 132, 255));
            palette.setColor(QPalette::HighlightedText, Qt::white);
            qApp->setPalette(palette);
        }
        const QString theme = dark ? QStringLiteral("dark-") : QStringLiteral("light-");
        QSettings().setValue("recent", QStringList{m_dir.filePath("forest.jpg"), m_dir.path()});
        {
            MainWindow window;
            window.resize(1100, 700);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            save(window, theme + QStringLiteral("01-start"));

            window.open({m_dir.filePath("dawn.jpg")});
            auto *view = window.findChild<ImageView *>();
            QTRY_VERIFY(view->hasImage());
            save(window, theme + QStringLiteral("02-image"));

            QTest::mouseMove(view, view->rect().center());
            QTest::mouseMove(view, view->rect().center() + QPoint(10, 10));
            save(window, theme + QStringLiteral("03-controls"));

            QTest::mouseMove(window.findChild<ImageView *>(), QPoint(300, 200));
            QTest::mouseMove(window.findChild<ImageView *>(), QPoint(310, 210));
            trigger(window, QStringLiteral("copyColor"));
            save(window, theme + QStringLiteral("10-pixel"));

            window.notify(QStringLiteral("Copied"));
            save(window, theme + QStringLiteral("04-message"));

            {
                QMimeData data;
                data.setUrls({QUrl::fromLocalFile(QDir::tempPath())});
                QDragEnterEvent enter(QPoint(200, 200), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(&window, &enter);
                save(window, theme + QStringLiteral("14-drop"));
                QDragLeaveEvent leave;
                QApplication::sendEvent(&window, &leave);
            }

            trigger(window, QStringLiteral("commands"));
            QTest::keyClicks(QApplication::focusWidget(), QStringLiteral("rot"));
            save(window, theme + QStringLiteral("05-palette"));
            trigger(window, QStringLiteral("escape"));

            trigger(window, QStringLiteral("shortcuts"));
            save(window, theme + QStringLiteral("06-shortcuts"));
            trigger(window, QStringLiteral("escape"));

            trigger(window, QStringLiteral("information"));
            save(window, theme + QStringLiteral("07-information"));
            trigger(window, QStringLiteral("histogram"));
            trigger(window, QStringLiteral("fileList"));
            QTest::qWait(600); // thumbnails
            save(window, theme + QStringLiteral("08-panels"));
            trigger(window, QStringLiteral("fileListGrid"));
            QTest::qWait(400);
            save(window, theme + QStringLiteral("09-grid"));
            trigger(window, QStringLiteral("fileListGrid"));
            for (const char *id : {"information", "histogram", "fileList"})
                trigger(window, QString::fromLatin1(id));

            {
                QSettings().setValue("ui/preferencesPage", 0);
                QList<QAction *> commands; // what Preferences lists: the commands, in their order
                for (QAction *action : window.findChildren<QAction *>()) {
                    if (action->property("defaults").isValid())
                        commands << action;
                }
                SettingsDialog dialog(commands, &window);
                dialog.show();
                save(dialog, theme + QStringLiteral("11-preferences"));
                dialog.findChild<QLineEdit *>(QStringLiteral("preferencesSearch"))->setText(QStringLiteral("memory"));
                save(dialog, theme + QStringLiteral("12-preferences-search"));
                dialog.findChild<QLineEdit *>(QStringLiteral("preferencesSearch"))->clear();
                dialog.findChild<QListWidget *>(QStringLiteral("categories"))->setCurrentRow(7);
                save(dialog, theme + QStringLiteral("13-preferences-keys"));
            }
        }
        qApp->setPalette(original);
    }

    // The menus as text: every entry with its key, for reviewing their order and names.
    void menus()
    {
        MainWindow window;
        QString text;
        std::function<void(QMenu *, int)> walk = [&](QMenu *menu, int depth) {
            const auto actions = menu->actions();
            for (QAction *action : actions) {
                const QString indent(depth * 2, QLatin1Char(' '));
                if (action->isSeparator()) {
                    text += indent + QStringLiteral("----\n");
                } else if (action->menu()) {
                    text += indent + action->text() + QStringLiteral(" >\n");
                    walk(action->menu(), depth + 1);
                } else {
                    text += indent + action->text();
                    if (!action->shortcuts().isEmpty())
                        text += QStringLiteral("    [") + action->shortcut().toString() + QLatin1Char(']');
                    if (action->isCheckable())
                        text += QStringLiteral("  (toggle)");
                    text += QLatin1Char('\n');
                }
            }
        };
        for (QAction *top : window.menuBar()->actions()) {
            text += top->text() + QLatin1Char('\n');
            walk(top->menu(), 1);
        }
        QFile file(QDir(m_out).filePath(QStringLiteral("menus.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text.toUtf8());
    }
};

QTEST_MAIN(ScreensTest)
#include "tst_screens.moc"
