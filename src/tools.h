// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QImage>
#include <QStringList>
#include <QWidget>

#include <array>
#include <atomic>

// Red, green, blue and luminance counts of an image.
struct Histogram
{
    std::array<quint32, 256> red{}, green{}, blue{}, luminance{};
    // Of the whole picture, or of `region` (in pixels of the image) without copying it out.
    static Histogram of(const QImage &image, const QRect &region = QRect());
};

class HistogramWidget : public QWidget
{
public:
    explicit HistogramWidget(QWidget *parent = nullptr);
    void setImage(const QImage &image, const QRect &region = QRect());
    void setNote(const QString &note); // what the counts are of, when not the whole image

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Histogram m_histogram;
    bool m_empty = true;
    QString m_note;
};

namespace Duplicates {

using Groups = QList<QStringList>;

// Files with identical content (SHA-256). Files of unique size are not read.
// Links and repeated paths to one file are not duplicates.
Groups exact(const QStringList &files, const std::atomic_bool *cancel = nullptr);
// 64-bit difference hash: similar looking images give similar bits.
quint64 differenceHash(const QImage &image);
// Groups whose hashes differ in at most `distance` bits from the first member.
Groups similar(const QStringList &files, int distance, const std::atomic_bool *cancel = nullptr);

} // namespace Duplicates
