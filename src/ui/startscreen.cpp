// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/startscreen.h"
#include "settings.h"

#include "ui/icons.h"
#include "ui/overlay.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QVBoxLayout>

namespace {
constexpr int kRecent = 6;
constexpr int kNameRole = Qt::UserRole + 1;
constexpr int kFolderRole = Qt::UserRole + 2;

// A recent item: its name, then where it is, quieter.
class RecentDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString name = index.data(kNameRole).toString();
        const QString folder = index.data(kFolderRole).toString();
        opt.text.clear();
        const QWidget *widget = opt.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
        QRect text = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget);
        painter->save();
        const QFontMetrics metrics(opt.font);
        const int nameWidth = qMin(metrics.horizontalAdvance(name), text.width());
        painter->setPen(opt.palette.color(QPalette::Text));
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, metrics.elidedText(name, Qt::ElideMiddle, text.width()));
        text.setLeft(text.left() + nameWidth + 12);
        QColor quiet = opt.palette.color(QPalette::Text);
        quiet.setAlpha(140);
        painter->setPen(quiet);
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, metrics.elidedText(folder, Qt::ElideMiddle, text.width()));
        painter->restore();
    }
};

// A folder as people say it: the home folder as "~".
QString shortened(const QString &path)
{
    const QString home = QDir::homePath();
    QString shown = path;
    if (shown == home || shown.startsWith(home + QLatin1Char('/')))
        shown.replace(0, home.size(), QStringLiteral("~"));
    return QDir::toNativeSeparators(shown);
}

QString keysOf(const QAction *action)
{
    return action && !action->shortcut().isEmpty()
               ? action->shortcut().toString(QKeySequence::NativeText)
               : QString();
}
} // namespace

StartScreen::StartScreen(QWidget *area, const Lookup &lookup, std::function<void(const QString &)> openPath)
    : QWidget(area)
    , m_lookup(lookup)
    , m_openPath(std::move(openPath))
    , m_recent(new QListWidget)
    , m_recentTitle(new QLabel(tr("Recent")))
    , m_hint(new QLabel)
{
    setObjectName(QStringLiteral("startScreen"));
    setAccessibleName(tr("Start"));
    area->installEventFilter(this);

    auto *outer = new QVBoxLayout(this);
    outer->addStretch(3);
    auto *column = new QVBoxLayout;
    column->setSpacing(10);

    const QIcon appIcon = QApplication::windowIcon();
    if (!appIcon.isNull()) {
        auto *logo = new QLabel;
        logo->setPixmap(appIcon.pixmap(QSize(88, 88), devicePixelRatioF()));
        logo->setAlignment(Qt::AlignCenter);
        column->addWidget(logo);
        column->addSpacing(8);
    }

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(28);
    grid->setVerticalSpacing(2);
    const std::pair<const char *, const char *> entries[] = {
        {"open", "image"}, {"openFolder", "folder"}, {"paste", "paste"}};
    int row = 0;
    for (const auto &[id, icon] : entries) {
        QAction *action = m_lookup(QString::fromLatin1(id));
        if (!action)
            continue;
        QString text = action->text();
        text.remove(QLatin1Char('&'));
        auto *button = new QPushButton(text);
        button->setObjectName(QStringLiteral("start-") + QString::fromLatin1(id));
        button->setFlat(true);
        button->setProperty("iconName", QString::fromLatin1(icon)); // not "icon": a button's own property
        button->setFocusPolicy(Qt::StrongFocus);
        button->setCursor(Qt::PointingHandCursor);
        button->installEventFilter(this);
        connect(button, &QPushButton::clicked, action, &QAction::trigger);
        auto *keys = new QLabel(keysOf(action));
        keys->setObjectName(QStringLiteral("keys"));
        grid->addWidget(button, row, 0, Qt::AlignLeft);
        grid->addWidget(keys, row, 1, Qt::AlignRight);
        m_buttons << button;
        ++row;
    }
    auto *centered = new QHBoxLayout;
    centered->addStretch();
    centered->addLayout(grid);
    centered->addStretch();
    column->addLayout(centered);

    column->addSpacing(14);
    m_recentTitle->setObjectName(QStringLiteral("recentTitle"));
    m_recentTitle->setAlignment(Qt::AlignCenter);
    column->addWidget(m_recentTitle);
    m_recent->setObjectName(QStringLiteral("recent"));
    m_recent->setAccessibleName(tr("Recent items"));
    m_recent->setFrameShape(QFrame::NoFrame);
    m_recent->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_recent->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_recent->setFixedWidth(420);
    m_recent->installEventFilter(this);
    m_recent->setItemDelegate(new RecentDelegate(m_recent));
    connect(m_recent, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        m_openPath(item->data(Qt::UserRole).toString());
    });
    auto *listRow = new QHBoxLayout;
    listRow->addStretch();
    listRow->addWidget(m_recent);
    listRow->addStretch();
    column->addLayout(listRow);

    column->addSpacing(10);
    m_hint->setObjectName(QStringLiteral("hint"));
    m_hint->setAlignment(Qt::AlignCenter);
    column->addWidget(m_hint);

    outer->addLayout(column);
    outer->addStretch(4);
    refresh();
}

void StartScreen::refresh()
{
    const QColor text = palette().color(QPalette::WindowText);
    const QColor quiet(text.red(), text.green(), text.blue(), 140);
    for (QPushButton *button : std::as_const(m_buttons))
        button->setIcon(Icons::get(button->property("iconName").toString(), text));
    setStyleSheet(QStringLiteral(
        "QPushButton { text-align: left; padding: 6px 10px; border-radius: 7px; font-size: 14px; }"
        "QPushButton:hover, QPushButton:focus { background: %1; }"
        "QLabel#keys, QLabel#hint, QLabel#recentTitle { color: %2; }"
        "QListWidget { background: transparent; }"
        "QListWidget::item { padding: 5px 8px; border-radius: 6px; }")
                      .arg(Overlay::isDark(this) ? QStringLiteral("rgba(255,255,255,26)")
                                                 : QStringLiteral("rgba(0,0,0,18)"),
                           quiet.name(QColor::HexArgb)));

    // Whether the recent files are still there is asked on a thread of its own: a network
    // share that does not answer must not hold up the window. The list fills when it is known.
    const QStringList recent = Settings::recent.value();
    const quint64 generation = ++m_generation;
    QPointer<StartScreen> self(this);
    QThreadPool::globalInstance()->start([self, recent, generation, text] {
        struct Found
        {
            QString path;
            bool folder;
        };
        QList<Found> found;
        for (const QString &path : recent) {
            const QFileInfo info(path);
            if (info.exists())
                found.append({path, info.isDir()});
            if (found.size() == kRecent)
                break;
        }
        if (!self)
            return; // the screen is gone: a queued call needs a live object to go to
        QMetaObject::invokeMethod(self.data(), [self, found, generation, text] {
            if (!self || generation != self->m_generation)
                return; // asked again since
            self->m_recent->clear();
            for (const Found &entry : found) {
                const QFileInfo info(entry.path);
                const QString folder = shortened(info.absolutePath());
                auto *item = new QListWidgetItem(
                    Icons::get(entry.folder ? QStringLiteral("folder") : QStringLiteral("image"), text),
                    QStringLiteral("%1   %2").arg(info.fileName(), folder));
                item->setData(Qt::UserRole, entry.path);
                item->setData(kNameRole, info.fileName());
                item->setData(kFolderRole, folder);
                item->setToolTip(QDir::toNativeSeparators(entry.path));
                self->m_recent->addItem(item);
            }
            self->m_recent->setFixedHeight(self->m_recent->count() > 0
                                               ? self->m_recent->count() * self->m_recent->sizeHintForRow(0) + 4
                                               : 0);
            self->m_recent->setVisible(self->m_recent->count() > 0);
            self->m_recentTitle->setVisible(self->m_recent->count() > 0);
        }, Qt::QueuedConnection);
    });

    QStringList hints{tr("Drop images here")};
    if (QAction *shortcuts = m_lookup(QStringLiteral("shortcuts")); !keysOf(shortcuts).isEmpty())
        hints << tr("%1 shows all keys").arg(keysOf(shortcuts));
    if (QAction *commands = m_lookup(QStringLiteral("commands")); !keysOf(commands).isEmpty())
        hints << tr("%1 finds any command").arg(keysOf(commands));
    m_hint->setText(hints.join(QStringLiteral("   ·   ")));
}

bool StartScreen::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parent() && event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
    } else if (event->type() == QEvent::ShortcutOverride) {
        // Enter opens, and the arrows move in the list, before the window's keys.
        const int key = static_cast<QKeyEvent *>(event)->key();
        const bool list = watched == m_recent;
        if (key == Qt::Key_Return || key == Qt::Key_Enter
            || (list && (key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Home || key == Qt::Key_End))) {
            event->accept();
            return true;
        }
    } else if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (auto *button = qobject_cast<QPushButton *>(watched);
            button && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
            button->click();
            return true;
        }
        if (watched == m_recent && (key == Qt::Key_Return || key == Qt::Key_Enter) && m_recent->currentItem()) {
            m_openPath(m_recent->currentItem()->data(Qt::UserRole).toString());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void StartScreen::showEvent(QShowEvent *event)
{
    setGeometry(parentWidget()->rect());
    refresh();
    QWidget::showEvent(event);
}
