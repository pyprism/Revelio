// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/commandpalette.h"

#include "ui/icons.h"

#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {

enum Role { KeysRole = Qt::UserRole + 1, DetailRole, IndexRole };

// The name on the left, its folder or menu after it, the keys on the right.
class EntryDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem plain = option;
        initStyleOption(&plain, index);
        const QString text = plain.text;
        plain.text.clear();
        QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &plain, painter, plain.widget);

        const bool selected = option.state & QStyle::State_Selected;
        const QColor ink = option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        QColor quiet = ink;
        quiet.setAlpha(150);
        const QRect area = option.rect.adjusted(12, 0, -12, 0);
        const QString keys = index.data(KeysRole).toString();
        const int keysWidth = keys.isEmpty() ? 0 : option.fontMetrics.horizontalAdvance(keys) + 16;
        painter->save();
        painter->setPen(ink);
        const QString shown = option.fontMetrics.elidedText(text, Qt::ElideRight, area.width() - keysWidth);
        painter->drawText(area, Qt::AlignVCenter | Qt::AlignLeft, shown);
        const QString detail = index.data(DetailRole).toString();
        const int used = option.fontMetrics.horizontalAdvance(shown) + 12;
        if (!detail.isEmpty() && used < area.width() - keysWidth) {
            painter->setPen(quiet);
            painter->drawText(area.adjusted(used, 0, -keysWidth, 0), Qt::AlignVCenter | Qt::AlignLeft,
                              option.fontMetrics.elidedText(detail, Qt::ElideMiddle, area.width() - keysWidth - used));
        }
        if (!keys.isEmpty()) {
            painter->setPen(quiet);
            painter->drawText(area, Qt::AlignVCenter | Qt::AlignRight, keys);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(option.fontMetrics.height() + 14);
        return size;
    }
};

} // namespace

CommandPalette::CommandPalette(QWidget *area)
    : Overlay(area)
    , m_field(new QLineEdit)
    , m_list(new QListWidget)
{
    setObjectName(QStringLiteral("commandPalette"));
    setAccessibleName(tr("Command palette"));
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(10, 10, 10, 10);
    column->setSpacing(8);
    m_field->setObjectName(QStringLiteral("paletteField"));
    m_field->setAccessibleName(tr("Search commands"));
    m_field->setPlaceholderText(tr("Type a command, a recent file, or an image number"));
    m_field->setClearButtonEnabled(true);
    m_field->installEventFilter(this);
    m_searchIcon = m_field->addAction(QIcon(), QLineEdit::LeadingPosition);
    m_searchIcon->setText(tr("Search"));
    column->addWidget(m_field);
    m_list->setObjectName(QStringLiteral("paletteList"));
    m_list->setAccessibleName(tr("Commands"));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setFocusPolicy(Qt::NoFocus); // typing stays in the field; arrows move the choice
    m_list->setItemDelegate(new EntryDelegate(m_list));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setUniformItemSizes(true);
    column->addWidget(m_list);
    connect(m_field, &QLineEdit::textChanged, this, &CommandPalette::fill);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { run(m_list->row(item)); });
    // Clicking elsewhere closes it, as a menu would.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (isRevealed() && now && !isAncestorOf(now))
            close();
    });
    themeChanged();
}

int CommandPalette::score(const QString &query, const QString &text)
{
    const QString q = query.simplified().toLower();
    const QString t = text.toLower();
    if (q.isEmpty())
        return 0;
    int total = 0;
    int at = 0;
    int run = 0;
    for (const QChar c : q) {
        if (c == QLatin1Char(' ')) {
            run = 0;
            continue;
        }
        const qsizetype found = t.indexOf(c, at);
        if (found < 0)
            return -1;
        const bool wordStart = found == 0 || !t.at(found - 1).isLetterOrNumber();
        run = found == at && at > 0 ? run + 1 : 0;
        total += 1 + (wordStart ? 8 : 0) + run * 4 - int(qMin<qsizetype>(found - at, 6));
        at = found + 1;
    }
    if (t.startsWith(q))
        total += 30;
    else if (t.contains(q))
        total += 15;
    return qMax(total, 1);
}

void CommandPalette::open(const QList<Entry> &entries, const QStringList &recentIds, int imageCount,
                          std::function<void(int)> goTo)
{
    m_entries = entries;
    m_recent = recentIds;
    m_imageCount = imageCount;
    m_goTo = std::move(goTo);
    takeFocusFrom(QApplication::focusWidget());
    m_field->clear();
    fill();
    reveal();
    m_field->setFocus(Qt::ShortcutFocusReason);
}

void CommandPalette::close()
{
    if (!isRevealed())
        return;
    conceal();
    giveFocusBack();
}

void CommandPalette::fill()
{
    m_list->clear();
    const QString query = m_field->text().trimmed();
    auto add = [this](const QString &text, const QString &detail, const QString &keys, int index) {
        auto *item = new QListWidgetItem(text, m_list);
        item->setData(DetailRole, detail);
        item->setData(KeysRole, keys);
        item->setData(IndexRole, index);
    };

    // A number goes to that image.
    bool isNumber = false;
    const int number = query.toInt(&isNumber);
    if (isNumber && m_imageCount > 0 && number >= 1 && number <= m_imageCount)
        add(tr("Go to image %1 of %2").arg(number).arg(m_imageCount), QString(), QString(), -2);

    QList<std::pair<int, int>> ranked; // score, entry
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &entry = m_entries.at(i);
        int value = 0;
        if (query.isEmpty()) {
            // Recent commands first, in the order last used; then everything by name.
            const qsizetype recent = m_recent.indexOf(entry.id);
            value = recent >= 0 ? 10000 - int(recent) : 0;
        } else {
            value = score(query, entry.text);
            if (value < 0)
                continue;
            if (m_recent.contains(entry.id))
                value += 6;
        }
        ranked.append({value, i});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [this](const auto &a, const auto &b) {
        if (a.first != b.first)
            return a.first > b.first;
        return m_entries.at(a.second).text.localeAwareCompare(m_entries.at(b.second).text) < 0;
    });
    for (const auto &[value, i] : std::as_const(ranked)) {
        const Entry &entry = m_entries.at(i);
        add(entry.text, entry.detail, entry.keys, i);
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
}

void CommandPalette::run(int row)
{
    QListWidgetItem *item = m_list->item(row);
    if (!item)
        return;
    const int index = item->data(IndexRole).toInt();
    std::function<void()> action;
    QString id;
    if (index == -2) {
        const int number = m_field->text().trimmed().toInt();
        action = [goTo = m_goTo, number] { goTo(number); };
    } else if (index >= 0 && index < m_entries.size()) {
        action = m_entries.at(index).run;
        id = m_entries.at(index).id;
    }
    close();
    if (!id.isEmpty())
        emit ran(id);
    if (action)
        action();
}

void CommandPalette::place()
{
    const int width = qMin(640, area()->width() - 40);
    const int rows = 9; // a steady size while typing
    const int height = m_field->sizeHint().height() + rows * (fontMetrics().height() + 14) + 40;
    resize(width, qMin(height, area()->height() - 40));
    move((area()->width() - width) / 2, qMin(64, area()->height() / 8));
}

void CommandPalette::themeChanged()
{
    const bool dark = isDark(this);
    const QColor text = foreground(this);
    if (m_searchIcon)
        m_searchIcon->setIcon(Icons::get(QStringLiteral("search"), text));
    setStyleSheet(QStringLiteral(
        "QLineEdit { padding: 7px 8px; border-radius: 7px; font-size: 15px; color: %1;"
        " background: %2; border: 1px solid %3; }"
        "QListWidget { background: transparent; color: %1; outline: none; }"
        "QListWidget::item { border-radius: 6px; }"
        "QListWidget::item:selected { background: palette(highlight); }"
        "QScrollBar:vertical { width: 8px; background: transparent; margin: 2px; }"
        "QScrollBar::handle:vertical { background: %4; border-radius: 3px; min-height: 30px; }"
        "QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }"
        "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }")
                      .arg(text.name(), dark ? QStringLiteral("rgba(255,255,255,14)") : QStringLiteral("rgba(0,0,0,8)"),
                           dark ? QStringLiteral("rgba(255,255,255,30)") : QStringLiteral("rgba(0,0,0,30)"),
                           dark ? QStringLiteral("rgba(255,255,255,60)") : QStringLiteral("rgba(0,0,0,50)")));
}

bool CommandPalette::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_field && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto *key = static_cast<QKeyEvent *>(event);
        const int code = key->key();
        const bool ours = code == Qt::Key_Escape || code == Qt::Key_Up || code == Qt::Key_Down
                          || code == Qt::Key_PageUp || code == Qt::Key_PageDown || code == Qt::Key_Return
                          || code == Qt::Key_Enter;
        if (ours && event->type() == QEvent::ShortcutOverride) {
            event->accept(); // before the window's own keys
            return true;
        }
        if (ours) {
            const int count = m_list->count();
            const int row = m_list->currentRow();
            switch (code) {
            case Qt::Key_Escape:
                close();
                break;
            case Qt::Key_Up:
                if (count > 0)
                    m_list->setCurrentRow((row - 1 + count) % count);
                break;
            case Qt::Key_Down:
                if (count > 0)
                    m_list->setCurrentRow((row + 1) % count);
                break;
            case Qt::Key_PageUp:
                m_list->setCurrentRow(qMax(0, row - 8));
                break;
            case Qt::Key_PageDown:
                m_list->setCurrentRow(qMin(count - 1, row + 8));
                break;
            default:
                run(row);
            }
            return true;
        }
    }
    return Overlay::eventFilter(watched, event);
}
