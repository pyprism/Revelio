// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/controlbar.h"

#include "ui/icons.h"
#include "ui/theme.h"

#include <QAction>
#include <QEnterEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QToolButton>

namespace {
// "Next (Right)": what the button does and its key.
QString tipFor(const QAction *action)
{
    QString tip = action->text();
    tip.remove(QLatin1Char('&')).remove(QStringLiteral("…"));
    if (!action->shortcut().isEmpty())
        tip += QStringLiteral(" (%1)").arg(action->shortcut().toString(QKeySequence::NativeText));
    return tip;
}
} // namespace

ControlBar::ControlBar(QWidget *area, const Lookup &lookup, std::function<void(double)> zoomTo,
                       std::function<QList<QAction *>()> menus)
    : Overlay(area)
    , m_lookup(lookup)
    , m_position(new QLabel)
    , m_zoom(new QToolButton)
{
    setObjectName(QStringLiteral("controls"));
    setAccessibleName(tr("Image controls"));
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(8, 5, 8, 5);
    row->setSpacing(2);
    auto separator = [row] {
        auto *line = new QFrame;
        line->setObjectName(QStringLiteral("separator"));
        line->setFixedSize(1, 18);
        row->addSpacing(5);
        row->addWidget(line);
        row->addSpacing(5);
    };

    m_position->setObjectName(QStringLiteral("position"));
    m_position->setMinimumWidth(56);
    m_position->setAlignment(Qt::AlignCenter);
    row->addWidget(m_position);
    row->addWidget(button(QStringLiteral("previous"), QStringLiteral("previous")));
    row->addWidget(button(QStringLiteral("next"), QStringLiteral("next")));
    separator();
    row->addWidget(button(QStringLiteral("zoomOut"), QStringLiteral("zoom-out")));

    // The zoom level; a click offers the fits and common levels.
    m_zoom->setObjectName(QStringLiteral("zoomLevel"));
    m_zoom->setFont(Theme::tabular(m_zoom->font()));
    m_position->setFont(Theme::tabular(m_position->font()));
    m_zoom->setToolTip(tr("Zoom level"));
    m_zoom->setAccessibleName(tr("Zoom level"));
    m_zoom->setFocusPolicy(Qt::NoFocus);
    m_zoom->setPopupMode(QToolButton::InstantPopup);
    m_zoom->setMinimumWidth(54);
    auto *zoomMenu = new QMenu(m_zoom);
    for (const char *id : {"fit", "fitWidth", "fitHeight", "actualSize"}) {
        if (QAction *action = m_lookup(QString::fromLatin1(id)))
            zoomMenu->addAction(action);
    }
    zoomMenu->addSeparator();
    for (int percent : {25, 50, 200, 400, 800}) {
        zoomMenu->addAction(QStringLiteral("%1%").arg(percent), this,
                            [zoomTo, percent] { zoomTo(percent); });
    }
    m_zoom->setMenu(zoomMenu);
    row->addWidget(m_zoom);

    row->addWidget(button(QStringLiteral("zoomIn"), QStringLiteral("zoom-in")));
    row->addWidget(button(QStringLiteral("fit"), QStringLiteral("fit")));
    separator();
    row->addWidget(button(QStringLiteral("rotateRight"), QStringLiteral("rotate")));
    row->addWidget(button(QStringLiteral("information"), QStringLiteral("info")));
    separator();

    // Everything else: the whole menu bar.
    auto *more = new QToolButton;
    more->setObjectName(QStringLiteral("more"));
    more->setToolTip(tr("All menus"));
    more->setAccessibleName(tr("All menus"));
    more->setFocusPolicy(Qt::NoFocus);
    more->setAutoRaise(true);
    more->setIconSize(QSize(20, 20));
    more->setPopupMode(QToolButton::InstantPopup);
    auto *moreMenu = new QMenu(more);
    connect(moreMenu, &QMenu::aboutToShow, moreMenu, [moreMenu, menus] {
        moreMenu->clear();
        moreMenu->addActions(menus());
    });
    more->setMenu(moreMenu);
    m_icons.insert(more, QStringLiteral("more"));
    m_buttons << more;
    row->addWidget(more);

    // While a menu is open the bar stays.
    for (QMenu *menu : {zoomMenu, moreMenu}) {
        connect(menu, &QMenu::aboutToShow, this, [this] { ++m_openMenus; });
        connect(menu, &QMenu::aboutToHide, this, [this] {
            m_openMenus = qMax(0, m_openMenus - 1);
            hideLater();
        });
    }

    m_timer.setSingleShot(true);
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (!m_pinned && !m_hovered && m_openMenus == 0)
            conceal();
    });
    setZoom(1.0);
    setPosition(0, 0);
    themeChanged();
}

QToolButton *ControlBar::button(const QString &id, const QString &icon)
{
    auto *tool = new QToolButton;
    tool->setObjectName(id);
    tool->setFocusPolicy(Qt::NoFocus);
    tool->setAutoRaise(true);
    tool->setIconSize(QSize(20, 20));
    m_icons.insert(tool, icon);
    m_buttons << tool;
    if (QAction *action = m_lookup(id)) {
        auto sync = [tool, action] {
            tool->setToolTip(tipFor(action));
            QString name = action->text();
            tool->setAccessibleName(name.remove(QLatin1Char('&')).remove(QStringLiteral("…")));
            tool->setEnabled(action->isEnabled());
            tool->setCheckable(action->isCheckable());
            tool->setChecked(action->isChecked());
        };
        sync();
        connect(action, &QAction::changed, tool, sync);
        connect(action, &QAction::toggled, tool, &QToolButton::setChecked);
        connect(tool, &QToolButton::clicked, action, [action] {
            // The button already flipped its own state; the action keeps the truth.
            action->trigger();
        });
    }
    return tool;
}

void ControlBar::setZoom(double zoom)
{
    m_zoom->setText(QStringLiteral("%1%").arg(qRound(zoom * 100)));
}

void ControlBar::setPosition(int index, int count)
{
    m_position->setVisible(count > 0);
    m_position->setText(count > 0 ? QStringLiteral("%1 / %2").arg(index + 1).arg(count) : QString());
    if (isVisible())
        place();
}

void ControlBar::setAvailable(bool available)
{
    m_available = available;
    if (!available)
        conceal();
    else if (m_pinned)
        reveal();
}

void ControlBar::setPinned(bool pinned)
{
    m_pinned = pinned;
    if (pinned && m_available)
        reveal();
    else
        hideLater();
}

void ControlBar::pulse()
{
    if (!m_available)
        return;
    reveal();
    hideLater();
}

void ControlBar::hideLater()
{
    if (!m_pinned)
        m_timer.start();
}

void ControlBar::place()
{
    adjustSize();
    const QSize size = sizeHint();
    resize(size);
    move((area()->width() - size.width()) / 2, area()->height() - size.height() - 10);
}

void ControlBar::themeChanged()
{
    const QColor text = foreground(this);
    const bool dark = isDark(this);
    for (auto it = m_icons.constBegin(); it != m_icons.constEnd(); ++it)
        it.key()->setIcon(Icons::get(it.value(), text));
    const QString hover = dark ? QStringLiteral("rgba(255,255,255,30)") : QStringLiteral("rgba(0,0,0,22)");
    const QString checked = dark ? QStringLiteral("rgba(255,255,255,48)") : QStringLiteral("rgba(0,0,0,36)");
    const QString line = dark ? QStringLiteral("rgba(255,255,255,40)") : QStringLiteral("rgba(0,0,0,40)");
    setStyleSheet(QStringLiteral(
        "QToolButton { border: none; border-radius: 7px; padding: 5px; color: %1; }"
        "QToolButton:hover { background: %2; }"
        "QToolButton:checked, QToolButton:pressed { background: %3; }"
        "QToolButton::menu-indicator { image: none; width: 0; }"
        "QToolButton:disabled { color: %4; }"
        "QLabel { color: %4; }"
        "QFrame#separator { background: %5; }")
                      .arg(text.name(), hover, checked, QColor(text.red(), text.green(), text.blue(), 150).name(QColor::HexArgb), line));
}

void ControlBar::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    m_timer.stop();
    Overlay::enterEvent(event);
}

void ControlBar::leaveEvent(QEvent *event)
{
    m_hovered = false;
    hideLater();
    Overlay::leaveEvent(event);
}
