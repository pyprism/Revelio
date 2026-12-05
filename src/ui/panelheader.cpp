// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/panelheader.h"

#include "ui/icons.h"

#include <QDockWidget>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

PanelHeader::PanelHeader(QDockWidget *dock)
    : QWidget(dock)
    , m_dock(dock)
    , m_title(new QLabel(dock->windowTitle()))
    , m_close(new QToolButton)
    , m_row(new QHBoxLayout(this))
{
    setObjectName(QStringLiteral("panelHeader"));
    m_row->setContentsMargins(10, 4, 4, 2);
    m_row->setSpacing(2);
    m_title->setObjectName(QStringLiteral("panelTitle"));
    QFont font = m_title->font();
    font.setWeight(QFont::DemiBold);
    m_title->setFont(font);
    m_row->addWidget(m_title);
    m_row->addStretch();
    m_close->setObjectName(QStringLiteral("panelClose"));
    m_close->setProperty("iconName", QStringLiteral("close"));
    m_close->setAutoRaise(true);
    m_close->setFocusPolicy(Qt::NoFocus);
    m_close->setIconSize(QSize(14, 14));
    m_close->setToolTip(tr("Close %1").arg(dock->windowTitle()));
    m_close->setAccessibleName(tr("Close %1").arg(dock->windowTitle()));
    connect(m_close, &QToolButton::clicked, dock, &QDockWidget::close);
    m_row->addWidget(m_close);
    connect(dock, &QDockWidget::windowTitleChanged, m_title, &QLabel::setText);
    refresh();
}

QToolButton *PanelHeader::addButton(const QString &name, const QString &icon, const QString &tip)
{
    auto *button = new QToolButton;
    button->setObjectName(name);
    button->setProperty("iconName", icon);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus); // a key for it is in the menus
    button->setIconSize(QSize(14, 14));
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    m_row->insertWidget(m_row->count() - 1, button);
    refresh();
    return button;
}

void PanelHeader::setButtonIcon(QToolButton *button, const QString &icon)
{
    button->setProperty("iconName", icon);
    refresh();
}

void PanelHeader::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange)
        refresh();
    QWidget::changeEvent(event);
}

void PanelHeader::refresh()
{
    const QColor text = palette().color(QPalette::WindowText);
    for (QToolButton *button : findChildren<QToolButton *>())
        button->setIcon(Icons::get(button->property("iconName").toString(), text));
    QPalette quiet = m_title->palette();
    QColor dim = text;
    dim.setAlpha(190);
    quiet.setColor(QPalette::WindowText, dim);
    m_title->setPalette(quiet);
}
