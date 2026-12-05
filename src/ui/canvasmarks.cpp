// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "ui/canvasmarks.h"

#include "ui/overlay.h"
#include "ui/theme.h"

#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

namespace {
constexpr int kDelay = 300; // a load quicker than this shows nothing
constexpr int kHeight = 2;
} // namespace

BusyLine::BusyLine(QWidget *area)
    : QWidget(area)
    , m_sweep(new QVariantAnimation(this))
{
    setObjectName(QStringLiteral("busyLine"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    m_delay.setSingleShot(true);
    m_delay.setInterval(kDelay);
    connect(&m_delay, &QTimer::timeout, this, [this] {
        setGeometry(0, 0, parentWidget()->width(), kHeight);
        raise();
        show();
        if (Overlay::isAnimated())
            m_sweep->start();
    });
    m_sweep->setStartValue(0.0);
    m_sweep->setEndValue(1.0);
    m_sweep->setDuration(1100);
    m_sweep->setLoopCount(-1);
    connect(m_sweep, &QVariantAnimation::valueChanged, this, [this] { update(); });
    area->installEventFilter(this);
    hide();
}

void BusyLine::start()
{
    if (!isVisible() && !m_delay.isActive())
        m_delay.start();
}

void BusyLine::stop()
{
    m_delay.stop();
    m_sweep->stop();
    hide();
}

void BusyLine::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const QColor accent = Theme::tokens(palette()).accent;
    if (m_sweep->state() != QAbstractAnimation::Running) {
        // Without animations: a steady, faint line says the same.
        QColor faint = accent;
        faint.setAlpha(120);
        painter.fillRect(rect(), faint);
        return;
    }
    // A segment a third of the width, crossing from left to right.
    const double t = m_sweep->currentValue().toDouble();
    const double span = width() / 3.0;
    const double x = -span + t * (width() + span);
    QLinearGradient gradient(x, 0, x + span, 0);
    QColor clear = accent;
    clear.setAlpha(0);
    gradient.setColorAt(0, clear);
    gradient.setColorAt(0.5, accent);
    gradient.setColorAt(1, clear);
    painter.fillRect(QRectF(x, 0, span, height()), gradient);
}

bool BusyLine::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parent() && event->type() == QEvent::Resize && isVisible())
        setGeometry(0, 0, parentWidget()->width(), kHeight);
    return QWidget::eventFilter(watched, event);
}

DropZone::DropZone(QWidget *area)
    : QWidget(area)
{
    setObjectName(QStringLiteral("dropZone"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    area->installEventFilter(this);
    hide();
}

void DropZone::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const Theme::Tokens t = Theme::tokens(palette());
    const QRectF zone = QRectF(rect()).adjusted(16, 16, -16, -16);
    QPainterPath path;
    path.addRoundedRect(zone, Theme::kRadiusLarge * 1.6, Theme::kRadiusLarge * 1.6);
    QColor fill = t.accent;
    fill.setAlpha(28);
    painter.fillPath(path, fill);
    QPen pen(t.accent, 2, Qt::DashLine);
    pen.setDashPattern({4, 4});
    painter.setPen(pen);
    painter.drawPath(path);
    // The words on a pill of their own: readable over any picture.
    QFont font = painter.font();
    font.setPointSizeF(font.pointSizeF() * 1.2);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const QString text = tr("Drop to open");
    const QSizeF size = QFontMetricsF(font).size(Qt::TextSingleLine, text) + QSizeF(36, 18);
    const QRectF pill(zone.center() - QPointF(size.width() / 2, size.height() / 2), size);
    QPainterPath shape;
    shape.addRoundedRect(pill, pill.height() / 2, pill.height() / 2);
    painter.fillPath(shape, Overlay::background(this));
    painter.setPen(Overlay::foreground(this));
    painter.drawText(pill, Qt::AlignCenter, text);
}

bool DropZone::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parent() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}
