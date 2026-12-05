// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/shortcutsheet.h"

#include <QAction>
#include <QApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

QString plain(QString text)
{
    return text.remove(QLatin1Char('&')).remove(QStringLiteral("…")).trimmed();
}

// The actions of a menu and its submenus that have keys.
void collect(QMenu *menu, const QString &prefix, QTreeWidgetItem *group)
{
    const auto actions = menu->actions();
    for (QAction *action : actions) {
        if (action->isSeparator())
            continue;
        if (QMenu *sub = action->menu()) {
            collect(sub, prefix + plain(sub->title()) + QStringLiteral(" › "), group);
            continue;
        }
        const QList<QKeySequence> keys = action->shortcuts();
        if (keys.isEmpty())
            continue;
        QStringList shown;
        for (const QKeySequence &key : keys)
            shown << key.toString(QKeySequence::NativeText);
        auto *item = new QTreeWidgetItem(group, {prefix + plain(action->text()),
                                                 shown.join(QStringLiteral("   or   "))});
        item->setData(0, Qt::UserRole, action->objectName());
    }
}

} // namespace

ShortcutSheet::ShortcutSheet(QWidget *area)
    : Overlay(area)
    , m_field(new QLineEdit)
    , m_tree(new QTreeWidget)
{
    setObjectName(QStringLiteral("shortcutSheet"));
    setAccessibleName(tr("Keyboard shortcuts"));
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(14, 12, 14, 12);
    column->setSpacing(8);
    auto *title = new QLabel(tr("Keyboard Shortcuts"));
    title->setObjectName(QStringLiteral("title"));
    column->addWidget(title);
    m_field->setObjectName(QStringLiteral("sheetField"));
    m_field->setAccessibleName(tr("Search shortcuts"));
    m_field->setPlaceholderText(tr("Search"));
    m_field->setClearButtonEnabled(true);
    m_field->installEventFilter(this);
    column->addWidget(m_field);
    m_tree->setObjectName(QStringLiteral("sheetTree"));
    m_tree->setAccessibleName(tr("Shortcuts"));
    m_tree->setColumnCount(2);
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(false);
    m_tree->setFrameShape(QFrame::NoFrame);
    m_tree->setFocusPolicy(Qt::NoFocus); // the field keeps the keys; the wheel scrolls
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setStretchLastSection(false);
    column->addWidget(m_tree);
    connect(m_field, &QLineEdit::textChanged, this, &ShortcutSheet::filter);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (isRevealed() && now && !isAncestorOf(now))
            close();
    });
    themeChanged();
}

void ShortcutSheet::open(const QList<QMenu *> &menus)
{
    m_tree->clear();
    for (QMenu *menu : menus) {
        auto *group = new QTreeWidgetItem(m_tree, {plain(menu->title())});
        group->setFirstColumnSpanned(true);
        QFont bold = group->font(0);
        bold.setBold(true);
        group->setFont(0, bold);
        group->setFlags(Qt::ItemIsEnabled);
        collect(menu, QString(), group);
        if (group->childCount() == 0)
            delete group;
    }
    m_tree->expandAll();
    takeFocusFrom(QApplication::focusWidget());
    m_field->clear();
    reveal();
    m_field->setFocus(Qt::ShortcutFocusReason);
}

void ShortcutSheet::close()
{
    if (!isRevealed())
        return;
    conceal();
    giveFocusBack();
}

void ShortcutSheet::filter(const QString &text)
{
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *group = m_tree->topLevelItem(g);
        int shown = 0;
        for (int i = 0; i < group->childCount(); ++i) {
            QTreeWidgetItem *item = group->child(i);
            const bool match = text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive)
                               || item->text(1).contains(text, Qt::CaseInsensitive);
            item->setHidden(!match);
            shown += match ? 1 : 0;
        }
        group->setHidden(shown == 0);
    }
}

void ShortcutSheet::place()
{
    const int width = qMin(720, area()->width() - 40);
    const int height = qMin(560, area()->height() - 40);
    resize(width, height);
    move((area()->width() - width) / 2, (area()->height() - height) / 2);
}

void ShortcutSheet::themeChanged()
{
    const QColor text = foreground(this);
    const bool dark = isDark(this);
    setStyleSheet(QStringLiteral(
        "QLabel#title { font-size: 16px; font-weight: 600; color: %1; }"
        "QLineEdit { padding: 6px 8px; border-radius: 7px; color: %1; background: %2; border: 1px solid %3; }"
        "QTreeWidget { background: transparent; color: %1; outline: none; }"
        "QTreeWidget::item { padding: 3px 4px; }"
        "QScrollBar:vertical { width: 8px; background: transparent; margin: 2px; }"
        "QScrollBar::handle:vertical { background: %4; border-radius: 3px; min-height: 30px; }"
        "QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }"
        "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }")
                      .arg(text.name(), dark ? QStringLiteral("rgba(255,255,255,14)") : QStringLiteral("rgba(0,0,0,8)"),
                           dark ? QStringLiteral("rgba(255,255,255,30)") : QStringLiteral("rgba(0,0,0,30)"),
                           dark ? QStringLiteral("rgba(255,255,255,60)") : QStringLiteral("rgba(0,0,0,50)")));
}

bool ShortcutSheet::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_field && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto *key = static_cast<QKeyEvent *>(event);
        const bool ours = key->key() == Qt::Key_Escape || key->key() == Qt::Key_PageUp
                          || key->key() == Qt::Key_PageDown || key->key() == Qt::Key_Up || key->key() == Qt::Key_Down;
        if (ours && event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        if (ours) {
            if (key->key() == Qt::Key_Escape)
                close();
            else
                QApplication::sendEvent(m_tree->verticalScrollBar(), event); // scroll the list
            return true;
        }
    }
    return Overlay::eventFilter(watched, event);
}
