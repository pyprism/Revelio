// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "tools.h"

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

Histogram Histogram::of(const QImage &image)
{
    Histogram result;
    if (image.isNull())
        return result;
    // Sampling about a quarter megapixel is plenty for the shape of the curve.
    const int step = qMax(1, int(std::sqrt(double(image.width()) * image.height() / 262144.0)));
    for (int y = 0; y < image.height(); y += step) {
        for (int x = 0; x < image.width(); x += step) {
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

void HistogramWidget::setImage(const QImage &image)
{
    m_empty = image.isNull();
    m_histogram = Histogram::of(image);
    update();
}

void HistogramWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor(24, 24, 24));
    if (m_empty)
        return;
    const std::pair<const std::array<quint32, 256> *, QColor> channels[] = {
        {&m_histogram.luminance, QColor(200, 200, 200)},
        {&m_histogram.red, QColor(230, 70, 70)},
        {&m_histogram.green, QColor(70, 200, 90)},
        {&m_histogram.blue, QColor(80, 130, 240)}};
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto &[counts, color] : channels) {
        const quint32 peak = qMax(1u, *std::max_element(counts->begin(), counts->end()));
        QPainterPath path;
        for (int i = 0; i < 256; ++i) {
            const QPointF point(i * (width() - 1) / 255.0,
                                height() - 1 - double((*counts)[i]) / peak * (height() - 2));
            if (i == 0)
                path.moveTo(point);
            else
                path.lineTo(point);
        }
        painter.setPen(color);
        painter.drawPath(path);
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
        QImageReader reader(path);
        reader.setDecideFormatFromContent(true);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.width() > 256 || size.height() > 256)
            reader.setScaledSize(size.scaled(256, 256, Qt::KeepAspectRatio).expandedTo({9, 8}));
        const QImage image = reader.read();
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
