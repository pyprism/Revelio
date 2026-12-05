// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/overlay.h"

#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>

namespace {
bool s_animated = true;
constexpr int kRadius = 10;
constexpr int kShadow = 6; // room around the panel for its shadow
} // namespace

Overlay::Overlay(QWidget *area)
    : QWidget(area)
    , m_opacity(new QGraphicsOpacityEffect(this))
    , m_fade(new QPropertyAnimation(m_opacity, "opacity", this))
{
    setAttribute(Qt::WA_NoSystemBackground);
    setGraphicsEffect(m_opacity);
    m_opacity->setOpacity(0.0);
    m_fade->setDuration(150);
    connect(m_fade, &QPropertyAnimation::finished, this, [this] {
        if (!m_revealed)
            hide();
    });
    area->installEventFilter(this);
    setContentsMargins(kShadow, kShadow, kShadow, kShadow);
    hide();
}

bool Overlay::isAnimated()
{
    return s_animated;
}

void Overlay::setAnimated(bool animated)
{
    s_animated = animated;
}

bool Overlay::isDark(const QWidget *widget)
{
    return widget->palette().color(QPalette::Window).lightness() < 128;
}

QColor Overlay::foreground(const QWidget *widget)
{
    return isDark(widget) ? QColor(238, 238, 240) : QColor(32, 32, 36);
}

QColor Overlay::background(const QWidget *widget)
{
    return isDark(widget) ? QColor(36, 36, 40, 230) : QColor(250, 250, 252, 240);
}

void Overlay::reveal()
{
    if (m_revealed && isVisible())
        return;
    m_revealed = true;
    place();
    show();
    raise();
    m_fade->stop();
    if (!s_animated) {
        m_opacity->setOpacity(1.0);
        return;
    }
    m_fade->setStartValue(m_opacity->opacity());
    m_fade->setEndValue(1.0);
    m_fade->start();
}

void Overlay::conceal()
{
    if (!m_revealed)
        return;
    m_revealed = false;
    m_fade->stop();
    if (!s_animated || !isVisible()) {
        m_opacity->setOpacity(0.0);
        hide();
        return;
    }
    m_fade->setStartValue(m_opacity->opacity());
    m_fade->setEndValue(0.0);
    m_fade->start();
}

void Overlay::giveFocusBack()
{
    if (m_previousFocus && m_previousFocus->isVisible() && !isAncestorOf(m_previousFocus))
        m_previousFocus->setFocus(Qt::OtherFocusReason);
    else if (QWidget *top = window())
        top->setFocus(Qt::OtherFocusReason);
    m_previousFocus = nullptr;
}

void Overlay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF panel = QRectF(rect()).adjusted(kShadow, kShadow, -kShadow, -kShadow);
    // A soft shadow: a few widening outlines, fainter as they grow.
    for (int i = kShadow; i > 0; --i) {
        QPainterPath ring;
        ring.addRoundedRect(panel.adjusted(-i, -i + 2, i, i + 2), kRadius + i, kRadius + i);
        painter.fillPath(ring, QColor(0, 0, 0, isDark(this) ? 10 : 6));
    }
    QPainterPath shape;
    shape.addRoundedRect(panel, kRadius, kRadius);
    painter.fillPath(shape, background(this));
    painter.setPen(QPen(isDark(this) ? QColor(255, 255, 255, 22) : QColor(0, 0, 0, 26), 1));
    painter.drawPath(shape);
}

bool Overlay::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == area() && event->type() == QEvent::Resize && isVisible())
        place();
    return QWidget::eventFilter(watched, event);
}

void Overlay::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange)
        themeChanged();
    QWidget::changeEvent(event);
}

// ---------------------------------------------------------------- Toast

Toast::Toast(QWidget *area)
    : Overlay(area)
    , m_label(new QLabel)
{
    setObjectName(QStringLiteral("toast"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(14, 8, 14, 8); // inside the room kept for the shadow
    layout->addWidget(m_label);
    m_label->setTextFormat(Qt::PlainText);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &Overlay::conceal);
    themeChanged();
}

void Toast::showMessage(const QString &text, Kind kind, int milliseconds)
{
    m_kind = kind;
    m_label->setText(text);
    themeChanged();
    adjustSize();
    reveal();
    place();
    // Errors stay long enough to be read twice.
    m_timer.start(milliseconds > 0 ? milliseconds : kind == Kind::Error ? 4500 : 1600);
}

QString Toast::text() const
{
    return isRevealed() ? m_label->text() : QString();
}

void Toast::place()
{
    adjustSize();
    const int width = qMin(sizeHint().width(), area()->width() - 24);
    resize(width, sizeHint().height());
    move((area()->width() - width) / 2, 18);
}

void Toast::themeChanged()
{
    QPalette palette = m_label->palette();
    palette.setColor(QPalette::WindowText,
                     m_kind == Kind::Error ? (isDark(this) ? QColor(255, 130, 120) : QColor(190, 30, 30))
                                           : foreground(this));
    m_label->setPalette(palette);
}
