// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// The panels around the image: one header style for all, File List thumbnails and grid.

#include "imageloader.h"
#include "mainwindow.h"

#include "ui/overlay.h"
#include "ui/panelheader.h"

#include <QAction>
#include <QDockWidget>
#include <QGraphicsOpacityEffect>
#include <QListWidget>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QSettings>
#include <QToolButton>

namespace {
constexpr int kThumbnail = 192; // pixels made per thumbnail, enough for the grid on HiDPI
constexpr int kListIcon = 36;
constexpr int kGridIcon = 96;

// The picture centered on a square of its own, so rows and cells line up.
QImage squareThumbnail(const QString &path)
{
    const LoadResult result = ImageLoader::decode(path, QSize(kThumbnail, kThumbnail), 0, false);
    if (result.image.isNull())
        return {};
    const QImage scaled = result.image.scaled(kThumbnail, kThumbnail, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImage square(kThumbnail, kThumbnail, QImage::Format_ARGB32_Premultiplied);
    square.fill(Qt::transparent);
    QPainter painter(&square);
    painter.drawImage((kThumbnail - scaled.width()) / 2, (kThumbnail - scaled.height()) / 2, scaled);
    return square;
}
} // namespace

void MainWindow::createPanelChrome()
{
    for (QDockWidget *dock : findChildren<QDockWidget *>()) {
        if (!dock->titleBarWidget())
            dock->setTitleBarWidget(new PanelHeader(dock));
        // A panel that opens fades in rather than appearing at once.
        connect(dock, &QDockWidget::visibilityChanged, this, [dock](bool visible) {
            QWidget *content = dock->widget();
            if (!visible || !content || !Overlay::isAnimated() || content->graphicsEffect())
                return;
            auto *effect = new QGraphicsOpacityEffect(content);
            effect->setOpacity(0.0);
            content->setGraphicsEffect(effect);
            auto *fade = new QPropertyAnimation(effect, "opacity", effect);
            fade->setDuration(140);
            fade->setStartValue(0.0);
            fade->setEndValue(1.0);
            fade->setEasingCurve(QEasingCurve::OutCubic);
            connect(fade, &QPropertyAnimation::finished, content, [content] { content->setGraphicsEffect(nullptr); });
            fade->start();
        });
    }

    // File List: thumbnails for the rows in sight, made a few at a time.
    m_thumbPool.setMaxThreadCount(2);
    m_thumbTimer.setSingleShot(true);
    m_thumbTimer.setInterval(60);
    connect(&m_thumbTimer, &QTimer::timeout, this, &MainWindow::requestThumbnails);
    connect(m_fileList->verticalScrollBar(), &QScrollBar::valueChanged, &m_thumbTimer,
            qOverload<>(&QTimer::start));

    auto *header = qobject_cast<PanelHeader *>(m_fileListDock->titleBarWidget());
    QAction *grid = findChild<QAction *>(QStringLiteral("fileListGrid"));
    if (header && grid) {
        QToolButton *button = header->addButton(QStringLiteral("fileListLayout"), QString(), grid->text().remove('&'));
        auto sync = [header, button, grid] {
            header->setButtonIcon(button, grid->isChecked() ? QStringLiteral("list") : QStringLiteral("grid"));
            button->setToolTip(grid->isChecked() ? tr("Show as a List") : tr("Show as Thumbnails"));
        };
        connect(button, &QToolButton::clicked, grid, &QAction::trigger);
        connect(grid, &QAction::toggled, button, sync);
        sync();
    }
    setFileListGrid(grid && grid->isChecked());
}

void MainWindow::setFileListGrid(bool on)
{
    m_fileList->setViewMode(on ? QListView::IconMode : QListView::ListMode);
    m_fileList->setIconSize(QSize(on ? kGridIcon : kListIcon, on ? kGridIcon : kListIcon));
    m_fileList->setMovement(QListView::Static); // icon mode would let items be dragged around
    m_fileList->setResizeMode(QListView::Adjust);
    m_fileList->setWrapping(on);
    m_fileList->setWordWrap(false);
    m_fileList->setGridSize(on ? QSize(kGridIcon + 20, kGridIcon + 30) : QSize());
    m_fileList->setSpacing(on ? 0 : 1);
    m_thumbTimer.start();
}

void MainWindow::requestThumbnails()
{
    if (!m_fileList || !m_fileListDock->isVisible() || m_fileList->count() == 0)
        return;
    // The rows in sight, and a screen's worth past them.
    const QRect area = m_fileList->viewport()->rect();
    int first = m_fileList->row(m_fileList->itemAt(area.topLeft() + QPoint(4, 4)));
    int last = m_fileList->row(m_fileList->itemAt(area.bottomRight() - QPoint(4, 4)));
    if (first < 0)
        first = 0;
    if (last < 0)
        last = m_fileList->count() - 1;
    last = qMin(m_fileList->count() - 1, last + (last - first + 1));
    for (int row = first; row <= last; ++row) {
        QListWidgetItem *item = m_fileList->item(row);
        const QString path = item->data(Qt::UserRole).toString();
        if (QPixmap *cached = m_thumbs.object(path)) {
            if (!item->data(Qt::UserRole + 1).toBool()) {
                item->setIcon(QIcon(*cached));
                item->setData(Qt::UserRole + 1, true);
            }
            continue;
        }
        if (m_thumbsPending.contains(path))
            continue;
        m_thumbsPending.insert(path);
        m_thumbPool.start([this, path, row] {
            const QImage image = m_cancelTools ? QImage() : squareThumbnail(path);
            QMetaObject::invokeMethod(this, [this, path, row, image] {
                m_thumbsPending.remove(path);
                if (image.isNull())
                    return;
                auto *pixmap = new QPixmap(QPixmap::fromImage(image));
                m_thumbs.insert(path, pixmap, int(image.sizeInBytes() / 1024));
                // Usually still in the row it was asked for; the list may have changed since.
                const auto holds = [&](QListWidgetItem *item) {
                    return item && item->data(Qt::UserRole).toString() == path;
                };
                QListWidgetItem *item = m_fileList->item(row);
                for (int i = 0; !holds(item) && i < m_fileList->count(); ++i)
                    item = m_fileList->item(i);
                if (holds(item)) {
                    item->setIcon(QIcon(*pixmap));
                    item->setData(Qt::UserRole + 1, true);
                }
            }, Qt::QueuedConnection);
        });
    }
}
