// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "contactsheet.h"

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QThreadPool>
#include <QVBoxLayout>

#include <cmath>

QImage buildContactSheet(const QList<QImage> &images, const QStringList &captions, int columns,
                         int cell)
{
    if (images.isEmpty())
        return {};
    constexpr int kGap = 10;
    constexpr int kMaxSide = 12000;
    if (columns <= 0)
        columns = qMax(1, int(std::ceil(std::sqrt(double(images.size())))));
    columns = qMin(columns, images.size());
    const bool labels = !captions.isEmpty();
    const int captionHeight = labels ? 18 : 0;
    const int rows = (images.size() + columns - 1) / columns;
    // Shrink the cells rather than build something enormous.
    // Not more than a side's worth either way, and not more than about 200 MB of pixels.
    constexpr qint64 kMaxPixels = 50LL * 1000 * 1000;
    while (cell > 32 && (columns * (cell + kGap) + kGap > kMaxSide
                         || rows * (cell + captionHeight + kGap) + kGap > kMaxSide
                         || qint64(columns * (cell + kGap) + kGap) * (rows * (cell + captionHeight + kGap) + kGap)
                                > kMaxPixels))
        cell = cell * 9 / 10;

    QImage sheet(columns * (cell + kGap) + kGap, rows * (cell + captionHeight + kGap) + kGap,
                 QImage::Format_RGB32);
    sheet.fill(QColor(0x30, 0x30, 0x30));
    QPainter painter(&sheet);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setPixelSize(11);
    painter.setFont(font);
    for (int i = 0; i < images.size(); ++i) {
        const int column = i % columns, row = i / columns;
        const QPoint origin(kGap + column * (cell + kGap),
                            kGap + row * (cell + captionHeight + kGap));
        const QImage &image = images.at(i);
        if (!image.isNull()) {
            const QSize size = image.size().scaled(cell, cell, Qt::KeepAspectRatio);
            const QRect target(origin + QPoint((cell - size.width()) / 2, (cell - size.height()) / 2),
                               size);
            painter.drawImage(target, image);
        }
        if (labels && i < captions.size()) {
            painter.drawText(QRect(origin.x(), origin.y() + cell, cell, captionHeight),
                             Qt::AlignCenter,
                             painter.fontMetrics().elidedText(captions.at(i), Qt::ElideMiddle, cell));
        }
    }
    return sheet;
}

PreviewDialog::PreviewDialog(const QString &title, const QImage &image, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    resize(860, 640);
    auto *label = new QLabel;
    label->setPixmap(QPixmap::fromImage(image));
    label->setAccessibleName(title);
    auto *scroll = new QScrollArea;
    scroll->setWidget(label);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *save = buttons->addButton(tr("Save As…"), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("saveSheet"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(save, &QPushButton::clicked, this, [this, image, save] {
        const QString target = QFileDialog::getSaveFileName(this, tr("Save As"),
                                                            QStringLiteral("contact-sheet.png"),
                                                            tr("Images (*.png *.jpg)"));
        if (target.isEmpty())
            return;
        // Encoding a large sheet takes a while: not on this thread.
        save->setEnabled(false);
        QPointer<PreviewDialog> self(this);
        QThreadPool::globalInstance()->start([self, image, target] {
            const bool ok = image.save(target);
            if (!self)
                return;
            QMetaObject::invokeMethod(self.data(), [self, ok] {
                if (!self)
                    return;
                if (QPushButton *button = self->findChild<QPushButton *>(QStringLiteral("saveSheet")))
                    button->setEnabled(true);
                if (!ok)
                    QMessageBox::warning(self, self->windowTitle(), tr("The picture could not be saved."));
            }, Qt::QueuedConnection);
        });
    });
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(scroll);
    layout->addWidget(buttons);
}
