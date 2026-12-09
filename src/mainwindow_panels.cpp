// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// The panels around the image: one header style for all, File List thumbnails and grid.

#include "colorvision.h"
#include "imageloader.h"
#include "mainwindow.h"
#include "settings.h"

#include "ui/overlay.h"
#include "ui/panelheader.h"

#include <QAction>
#include <QDockWidget>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QListWidget>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QToolButton>

namespace {
constexpr int kThumbnail = 192; // pixels made per thumbnail, enough for the grid on HiDPI
constexpr int kListIcon = 36;
constexpr int kGridIcon = 96;

// The picture centered on a square of its own, so rows and cells line up.
// The correction thumbnails follow, if the setting asks for it: the colors, not the
// highlight or the patterns (those would remake them at every press). 0: none.
ColorVision::Display thumbnailLook()
{
    ColorVision::Display look = ColorVision::display();
    look.highlight = ColorVision::Hue::None;
    look.patterns = false;
    return Settings::colorVisionThumbnails.value() ? look : ColorVision::Display{};
}
quint64 lookKey(const ColorVision::Display &look)
{
    if (look.isNone())
        return 0;
    QByteArray bytes(reinterpret_cast<const char *>(look.correction.m.data()), 9 * sizeof(float));
    bytes.append(reinterpret_cast<const char *>(look.seenAs.m.data()), 9 * sizeof(float));
    return qHash(bytes, 0) | 1;
}

QImage squareThumbnail(const QString &path, const ColorVision::Display &look)
{
    const LoadResult result = ImageLoader::decode(path, QSize(kThumbnail, kThumbnail), 0, false);
    if (result.image.isNull())
        return {};
    const QImage scaled = result.image.scaled(kThumbnail, kThumbnail, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImage square(kThumbnail, kThumbnail, QImage::Format_ARGB32_Premultiplied);
    square.fill(Qt::transparent);
    QPainter painter(&square);
    painter.drawImage((kThumbnail - scaled.width()) / 2, (kThumbnail - scaled.height()) / 2, scaled);
    painter.end();
    const QImage corrected = ColorVision::forDisplay(square, look);
    return corrected.isNull() ? square : corrected;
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
    QAction *grid = action(QStringLiteral("fileListGrid"));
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
    // The rows were sized for the other mode (blank pictures of its size); make them again.
    m_listed.clear();
    refreshFileList();
    m_thumbTimer.start();
}

void MainWindow::requestThumbnails()
{
    if (!m_fileList || !m_fileListDock->isVisible() || m_fileList->count() == 0 || !Settings::thumbnails.value())
        return;
    // The rows in sight and a screen's worth above and below keep their pictures; the others
    // let go of theirs, so what the list holds stays near what the cache may hold.
    const QRect area = m_fileList->viewport()->rect();
    const QRect near = area.adjusted(0, -area.height(), 0, area.height());
    const int count = m_fileList->count();
    const auto rectOf = [this](int row) { return m_fileList->visualItemRect(m_fileList->item(row)); };
    // Rows run from the top down, so the ones in range are found by halving, not by asking every row.
    int low = 0, high = count;
    while (low < high) {
        const int middle = (low + high) / 2;
        if (rectOf(middle).bottom() < near.top())
            low = middle + 1;
        else
            high = middle;
    }
    const int first = low;
    int last = first;
    while (last < count && rectOf(last).top() <= near.bottom())
        ++last;
    for (int row = first; row < last; ++row)
        requestThumbnail(m_fileList->item(row), row);
    // Release the pictures that went out of range: after a rebuild any row may hold one, and
    // otherwise only the rows of the range before this one can.
    const auto release = [this](int row) {
        QListWidgetItem *item = m_fileList->item(row);
        if (item && item->data(Qt::UserRole + 1).toBool()) {
            item->setIcon(QIcon());
            item->setData(Qt::UserRole + 1, false);
        }
    };
    if (m_thumbFullPass) {
        for (int row = 0; row < count; ++row) {
            if (row < first || row >= last)
                release(row);
        }
    } else {
        for (int row = qMax(0, m_thumbFirst); row < qMin(count, m_thumbLast); ++row) {
            if (row < first || row >= last)
                release(row);
        }
    }
    m_thumbFullPass = false;
    m_thumbFirst = first;
    m_thumbLast = last;
}

void MainWindow::requestThumbnail(QListWidgetItem *item, int row)
{
    const QString path = item->data(Qt::UserRole).toString();
    const Thumbnail *cached = m_thumbs.object(path);
    const ColorVision::Display look = thumbnailLook();
    const quint64 key = lookKey(look);
    const bool current = cached && cached->look == key; // not made under another correction
    if (current && item->data(Qt::UserRole + 1).toBool())
        return; // shown, and checked when it was put there
    if (cached && !cached->pixmap.isNull()) {
        item->setIcon(QIcon(cached->pixmap));
        item->setData(Qt::UserRole + 1, true);
    }
    if (m_thumbsPending.contains(path))
        return;
    // A kept picture, or a file that could not be read, is made again only if the file changed.
    const qint64 modified = current ? cached->modified : -1, size = current ? cached->size : -1;
    m_thumbsPending.insert(path);
    m_thumbPool.start([this, path, row, modified, size, look, key] {
        const QFileInfo info(path);
        const qint64 now = info.lastModified().toMSecsSinceEpoch(), bytes = info.size();
        QImage image;
        if (!m_cancelTools && (now != modified || bytes != size))
            image = squareThumbnail(path, look);
        const bool unchanged = now == modified && bytes == size;
        QMetaObject::invokeMethod(this, [this, path, row, image, now, bytes, unchanged, key] {
            m_thumbsPending.remove(path);
            if (unchanged || !Settings::thumbnails.value())
                return;
            // A file that gives no picture is remembered, so that it is not tried again and again.
            const QPixmap pixmap = image.isNull() ? QPixmap() : QPixmap::fromImage(image);
            const int cost = qMax(1, int(image.sizeInBytes() / 1024));
            m_thumbs.insert(path, new Thumbnail{pixmap, now, bytes, key}, cost); // may be refused
            if (pixmap.isNull())
                return;
            // Usually still in the row it was asked for; the list may have changed since.
            const auto holds = [&](QListWidgetItem *item) {
                return item && item->data(Qt::UserRole).toString() == path;
            };
            QListWidgetItem *item = m_fileList->item(row);
            for (int i = 0; !holds(item) && i < m_fileList->count(); ++i)
                item = m_fileList->item(i);
            // A row that went out of range while the picture was made does not keep it.
            const int at = item ? m_fileList->row(item) : -1;
            if (holds(item) && at >= m_thumbFirst && at < m_thumbLast) {
                item->setIcon(QIcon(pixmap));
                item->setData(Qt::UserRole + 1, true);
            }
        }, Qt::QueuedConnection);
    });
}
