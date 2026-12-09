// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "tools.h"

#include "extraformats.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QtAlgorithms>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX // keep std::min and std::max usable
#endif
#include <windows.h>
#endif

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

Histogram Histogram::of(const QImage &image, const QRect &region)
{
    Histogram result;
    if (image.isNull())
        return result;
    const QRect area = region.isNull() ? image.rect() : region.intersected(image.rect());
    if (area.isEmpty())
        return result;
    // Sampling about a quarter megapixel is plenty for the shape of the curve.
    const int step = qMax(1, int(std::sqrt(double(area.width()) * area.height() / 262144.0)));
    for (int y = area.top(); y <= area.bottom(); y += step) {
        for (int x = area.left(); x <= area.right(); x += step) {
            const QRgb pixel = image.pixel(x, y);
            ++result.red[qRed(pixel)];
            ++result.green[qGreen(pixel)];
            ++result.blue[qBlue(pixel)];
            ++result.luminance[qGray(pixel)];
        }
    }
    return result;
}

HistogramWidget::HistogramWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(256, 120);
}

void HistogramWidget::setImage(const QImage &image, const QRect &region)
{
    m_empty = image.isNull();
    m_histogram = Histogram::of(image, region);
    update();
}

void HistogramWidget::setNote(const QString &note)
{
    m_note = note;
    update();
}

void HistogramWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // In the theme's colors: a panel of its own, faint quarter marks for orientation.
    const QColor window = palette().color(QPalette::Window);
    const bool dark = window.lightness() < 128;
    const QRectF plot = QRectF(rect()).adjusted(8, 8, -8, -8);
    QPainterPath frame;
    frame.addRoundedRect(plot, 6, 6);
    painter.fillPath(frame, dark ? window.darker(140) : window.darker(104));
    painter.setPen(QPen(dark ? QColor(255, 255, 255, 22) : QColor(0, 0, 0, 22), 1));
    for (int quarter = 1; quarter < 4; ++quarter) {
        const double x = plot.left() + plot.width() * quarter / 4.0;
        painter.drawLine(QPointF(x, plot.top() + 4), QPointF(x, plot.bottom() - 4));
    }
    if (m_empty)
        return;
    const QRectF area = plot.adjusted(4, 6, -4, -4);
    auto curve = [&area](const std::array<quint32, 256> &counts) {
        // Lightly smoothed: 8-bit files leave combs of empty levels that hide the shape.
        std::array<double, 256> smooth{};
        for (int i = 0; i < 256; ++i)
            smooth[i] = (counts[qMax(0, i - 1)] + 2.0 * counts[i] + counts[qMin(255, i + 1)]) / 4.0;
        const double peak = qMax(1.0, *std::max_element(smooth.begin(), smooth.end()));
        QPainterPath path(QPointF(area.left(), area.bottom()));
        for (int i = 0; i < 256; ++i)
            path.lineTo(area.left() + i * area.width() / 255.0, area.bottom() - smooth[i] / peak * area.height());
        path.lineTo(area.right(), area.bottom());
        return path;
    };
    // Brightness as a soft area, the three channels as lines over it.
    const QPainterPath luminance = curve(m_histogram.luminance);
    painter.fillPath(luminance, dark ? QColor(255, 255, 255, 46) : QColor(0, 0, 0, 34));
    const std::pair<const std::array<quint32, 256> *, QColor> channels[] = {
        {&m_histogram.red, QColor(235, 80, 80, 210)},
        {&m_histogram.green, QColor(70, 200, 100, 210)},
        {&m_histogram.blue, QColor(90, 140, 245, 210)}};
    painter.setBrush(Qt::NoBrush);
    for (const auto &[counts, color] : channels) {
        painter.setPen(QPen(color, 1.2));
        painter.drawPath(curve(*counts));
    }
    if (!m_note.isEmpty()) {
        QColor ink = palette().color(QPalette::WindowText);
        ink.setAlpha(170);
        painter.setPen(ink);
        painter.drawText(plot.adjusted(8, 4, -8, -4), Qt::AlignTop | Qt::AlignLeft, m_note);
    }
}

namespace {

// One entry per file on disk. Symbolic links are left out altogether, and
// further names (hard links) of a file already listed are dropped.
QStringList distinctFiles(const QStringList &files)
{
    QStringList result;
    QSet<QString> seen;
    for (const QString &path : files) {
        const QFileInfo info(path);
        if (info.isSymLink() || !info.exists())
            continue;
        QString identity = info.canonicalFilePath();
#ifdef Q_OS_UNIX
        struct stat status;
        if (::stat(QFile::encodeName(path).constData(), &status) == 0)
            identity = QStringLiteral("%1:%2").arg(quint64(status.st_dev)).arg(quint64(status.st_ino));
#elif defined(Q_OS_WIN)
        // Hard links share a volume and a file index.
        const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),
                                          0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION details;
            if (GetFileInformationByHandle(handle, &details))
                identity = QStringLiteral("%1:%2:%3").arg(details.dwVolumeSerialNumber)
                               .arg(details.nFileIndexHigh).arg(details.nFileIndexLow);
            CloseHandle(handle);
        }
#endif
        if (seen.contains(identity))
            continue;
        seen.insert(identity);
        result << path;
    }
    return result;
}

// Mean color and spread of a tiny copy of the image.
struct Signature
{
    QString path;
    quint64 hash = 0;
    int red = 0, green = 0, blue = 0;
    bool detailed = false;
};

Signature signatureOf(const QString &path, const QImage &image)
{
    Signature result;
    result.path = path;
    result.hash = Duplicates::differenceHash(image);
    const QImage small = image.scaled(9, 8, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    double sum = 0, squares = 0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 9; ++x) {
            const QRgb pixel = small.pixel(x, y);
            result.red += qRed(pixel);
            result.green += qGreen(pixel);
            result.blue += qBlue(pixel);
            sum += qGray(pixel);
            squares += double(qGray(pixel)) * qGray(pixel);
        }
    }
    result.red /= 72;
    result.green /= 72;
    result.blue /= 72;
    // A flat picture, or one with no horizontal detail, hashes like any other such picture.
    result.detailed = result.hash != 0 && squares / 72 - (sum / 72) * (sum / 72) > 25;
    return result;
}

bool sameColors(const Signature &a, const Signature &b)
{
    constexpr int kTolerance = 24;
    return std::abs(a.red - b.red) <= kTolerance && std::abs(a.green - b.green) <= kTolerance
           && std::abs(a.blue - b.blue) <= kTolerance;
}

} // namespace

Duplicates::Groups Duplicates::exact(const QStringList &files, const std::atomic_bool *cancel)
{
    QHash<qint64, QStringList> bySize;
    const QStringList distinct = distinctFiles(files);
    for (const QString &path : distinct)
        bySize[QFileInfo(path).size()] << path;

    QHash<QByteArray, QStringList> byHash;
    for (const QStringList &candidates : std::as_const(bySize)) {
        if (candidates.size() < 2)
            continue;
        for (const QString &path : candidates) {
            if (cancel && cancel->load())
                return {};
            QFile file(path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (file.open(QIODevice::ReadOnly) && hash.addData(&file))
                byHash[hash.result()] << path;
        }
    }
    Groups groups;
    for (QStringList group : std::as_const(byHash)) {
        if (group.size() > 1) {
            group.sort();
            groups << group;
        }
    }
    std::sort(groups.begin(), groups.end(),
              [](const QStringList &a, const QStringList &b) { return a.first() < b.first(); });
    return groups;
}

quint64 Duplicates::differenceHash(const QImage &image)
{
    const QImage small = image.scaled(9, 8, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    quint64 hash = 0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x)
            hash = (hash << 1) | (qGray(small.pixel(x, y)) > qGray(small.pixel(x + 1, y)) ? 1 : 0);
    }
    return hash;
}

Duplicates::Groups Duplicates::similar(const QStringList &files, int distance,
                                       const std::atomic_bool *cancel)
{
    QList<Signature> signatures;
    const QStringList distinct = distinctFiles(files);
    for (const QString &path : distinct) {
        if (cancel && cancel->load())
            return {};
        const QImage image = ExtraFormats::loadAny(path, 256);
        if (image.isNull())
            continue;
        const Signature signature = signatureOf(path, image);
        if (signature.detailed)
            signatures.append(signature);
    }
    Groups groups;
    QList<bool> used(signatures.size(), false);
    for (int i = 0; i < signatures.size(); ++i) {
        if (used[i])
            continue;
        QStringList group{signatures[i].path};
        for (int j = i + 1; j < signatures.size(); ++j) {
            if (!used[j] && sameColors(signatures[i], signatures[j])
                && qPopulationCount(signatures[i].hash ^ signatures[j].hash) <= uint(distance)) {
                group << signatures[j].path;
                used[j] = true;
            }
        }
        if (group.size() > 1)
            groups << group;
    }
    return groups;
}
