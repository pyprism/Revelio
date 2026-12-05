// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/theme.h"

#include <QApplication>
#include <QEvent>
#include <QPointer>

namespace Theme {

Tokens tokens(const QPalette &palette)
{
    Tokens t;
    const QColor window = palette.color(QPalette::Window);
    const QColor text = palette.color(QPalette::WindowText);
    t.dark = window.lightness() < 128;
    t.surface = window;
    t.canvas = t.dark ? window.darker(135) : window.darker(106);
    t.raised = t.dark ? window.lighter(125) : palette.color(QPalette::Base);
    t.line = t.dark ? QColor(255, 255, 255, 26) : QColor(0, 0, 0, 26);
    t.text = text;
    t.textSecondary = QColor(text.red(), text.green(), text.blue(), 170);
    t.textFaint = QColor(text.red(), text.green(), text.blue(), 115);
    t.accent = palette.color(QPalette::Highlight);
    t.accentSoft = QColor(t.accent.red(), t.accent.green(), t.accent.blue(), t.dark ? 90 : 60);
    t.hover = t.dark ? QColor(255, 255, 255, 16) : QColor(0, 0, 0, 12);
    return t;
}

QString css(const QColor &color)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

QFont tabular(QFont font)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) // font features came with Qt 6.7
    font.setFeature(QFont::Tag("tnum"), 1);
#endif
    return font;
}

namespace {

// Only what the platform's own look gets wrong for a photo viewer: panels, lists,
// selection, focus, scroll bars, dividers. Buttons, menus and fields stay native.
QString styleSheet(const Tokens &t)
{
    QString sheet = QStringLiteral(R"(
QMainWindow::separator { background: transparent; width: 5px; height: 5px; border: none; }
QMainWindow::separator:hover { background: %ACCENTSOFT%; }

QDockWidget > QWidget { background: %SURFACE%; }
QDockWidget QAbstractItemView {
    background: transparent; border: 1px solid transparent; border-radius: %R%px; outline: 0;
    margin: 0 6px 6px 6px;
}
QDockWidget QAbstractItemView:focus { border-color: %ACCENT%; }
QDockWidget QAbstractItemView::item { border-radius: %R%px; padding: 2px 4px; color: %TEXT%; }
QDockWidget QAbstractItemView::item:hover { background: %HOVER%; }
QDockWidget QAbstractItemView::item:selected { background: %ACCENTSOFT%; color: %TEXT%; }
QDockWidget QTreeView { show-decoration-selected: 0; }
QDockWidget QLineEdit {
    background: %HOVER%; border: 1px solid transparent; border-radius: %R%px; padding: 4px 8px;
    color: %TEXT%; margin: 0 6px 4px 6px;
}
QDockWidget QLineEdit:focus { border-color: %ACCENT%; }

QStatusBar { background: %SURFACE%; border-top: 1px solid %LINE%; }
QStatusBar QLabel { color: %SECONDARY%; }

QHeaderView::section {
    background: transparent; border: none; border-bottom: 1px solid %LINE%; padding: 4px 8px;
    color: %SECONDARY%;
}

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle { background: %FAINT%; border-radius: 3px; border: 1px solid transparent; }
QScrollBar::handle:hover { background: %SECONDARY%; }
QScrollBar::handle:vertical { min-height: 28px; }
QScrollBar::handle:horizontal { min-width: 28px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; border: none; background: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
)");
    QColor faint = t.textFaint;
    faint.setAlpha(t.dark ? 70 : 60);
    sheet.replace(QStringLiteral("%R%"), QString::number(kRadius));
    sheet.replace(QStringLiteral("%ACCENTSOFT%"), css(t.accentSoft));
    sheet.replace(QStringLiteral("%ACCENT%"), css(t.accent));
    sheet.replace(QStringLiteral("%SURFACE%"), css(t.surface));
    sheet.replace(QStringLiteral("%TEXT%"), css(t.text));
    sheet.replace(QStringLiteral("%SECONDARY%"), css(t.textSecondary));
    sheet.replace(QStringLiteral("%FAINT%"), css(faint));
    sheet.replace(QStringLiteral("%HOVER%"), css(t.hover));
    sheet.replace(QStringLiteral("%LINE%"), css(t.line));
    return sheet;
}

// Writes the sheet again when the system's colors or the accent change.
class Watcher : public QObject
{
public:
    using QObject::QObject;
    void refresh()
    {
        auto *app = qobject_cast<QApplication *>(parent());
        const QString sheet = styleSheet(tokens(QApplication::palette()));
        if (app->styleSheet() != sheet) {
            m_busy = true;
            app->setStyleSheet(sheet);
            m_busy = false;
        }
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == parent() && !m_busy
            && (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::ThemeChange))
            refresh();
        return QObject::eventFilter(watched, event);
    }

private:
    bool m_busy = false;
};

} // namespace

void install(QApplication *app)
{
    static QPointer<Watcher> watcher;
    if (!watcher) {
        watcher = new Watcher(app);
        app->installEventFilter(watcher);
    }
    watcher->refresh();
}

} // namespace Theme
