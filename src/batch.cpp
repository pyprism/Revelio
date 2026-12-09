// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "batch.h"

#include "extraformats.h"
#include "fileops.h"

#include <QComboBox>
#include <QDateTime>
#include <QHash>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QTransform>
#include <QVBoxLayout>

namespace Batch {

QString expandName(const QString &pattern, const QFileInfo &file, int position)
{
    QString name = pattern;
    name.replace(QStringLiteral("{name}"), file.completeBaseName());
    name.replace(QStringLiteral("{ext}"), file.suffix());
    name.replace(QStringLiteral("{n}"), QStringLiteral("%1").arg(position, 3, 10, QLatin1Char('0')));
    name.replace(QStringLiteral("{date}"), file.lastModified().toString(QStringLiteral("yyyyMMdd")));
    name.replace(QStringLiteral("{parent}"), QDir(file.absolutePath()).dirName());
    // Without {ext} in the pattern the extension is kept.
    if (!pattern.contains(QStringLiteral("{ext}")) && !file.suffix().isEmpty()
        && !name.endsWith(QLatin1Char('.') + file.suffix(), Qt::CaseInsensitive))
        name += QLatin1Char('.') + file.suffix();
    return name;
}

QString checkNames(const QStringList &paths, const QStringList &newNames)
{
    QSet<QString> seen;
    const QSet<QString> moving(paths.begin(), paths.end());
    for (int i = 0; i < paths.size(); ++i) {
        const QString &name = newNames.at(i);
        if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..")
            || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')))
            return QObject::tr("\"%1\" is not a valid file name.").arg(name);
        const QString target = QDir(QFileInfo(paths.at(i)).absolutePath()).filePath(name);
        const QString key = QFileInfo(target).absoluteFilePath().toLower();
        if (seen.contains(key))
            return QObject::tr("Two files would be named \"%1\". Add {n} to the pattern.").arg(name);
        seen.insert(key);
        if (QFileInfo::exists(target) && !moving.contains(QFileInfo(target).absoluteFilePath())
            && !FileOps::isSameFile(target, paths.at(i)))
            return QObject::tr("\"%1\" already exists.").arg(name);
    }
    if (renameOrder(paths, newNames).size() != paths.size())
        return QObject::tr("The files would swap names. Use another pattern.");
    return {};
}

QList<int> renameOrder(const QStringList &paths, const QStringList &newNames)
{
    const auto key = [](const QString &path) { return QFileInfo(path).absoluteFilePath().toLower(); };
    QHash<QString, int> at; // where each file is now
    for (int i = 0; i < paths.size(); ++i)
        at.insert(key(paths.at(i)), i);
    QList<int> blocker(paths.size(), -1); // the file that must move first
    for (int i = 0; i < paths.size(); ++i) {
        const QString target = key(QDir(QFileInfo(paths.at(i)).absolutePath()).filePath(newNames.at(i)));
        const int other = at.value(target, -1);
        blocker[i] = other == i ? -1 : other;
    }
    QList<int> order;
    QList<char> state(paths.size(), 0); // 0 new, 1 on the way, 2 done
    for (int start = 0; start < paths.size(); ++start) {
        QList<int> chain;
        for (int i = start; i >= 0 && state[i] != 2; i = blocker[i]) {
            if (state[i] == 1)
                return {}; // a circle
            state[i] = 1;
            chain << i;
        }
        for (auto it = chain.crbegin(); it != chain.crend(); ++it) {
            state[*it] = 2;
            order << *it;
        }
    }
    return order;
}

QString convert(const QString &source, const ConvertOptions &options, QString *written)
{
    QString readError;
    QImage image = ExtraFormats::loadAny(source, 0, &readError);
    if (image.isNull())
        return QObject::tr("%1 could not be read: %2")
            .arg(QDir::toNativeSeparators(source), readError);
    if (options.rotate % 360 != 0)
        image = image.transformed(QTransform().rotate(options.rotate % 360));
    if (options.longSide > 0 && qMax(image.width(), image.height()) > options.longSide)
        image = image.scaled(options.longSide, options.longSide, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);

    const QFileInfo info(source);
    QString format = options.format.isEmpty() ? info.suffix().toLower() : options.format;
    if (!QImageWriter::supportedImageFormats().contains(format.toLatin1()))
        format = QStringLiteral("png"); // animated or read-only formats become PNG
    if (format == QLatin1String("jpg") || format == QLatin1String("jpeg"))
        image = image.convertToFormat(image.hasAlphaChannel() ? QImage::Format_RGB32 : image.format());

    const QString folder = options.folder.isEmpty() ? info.absolutePath() : options.folder;
    if (!QDir().mkpath(folder))
        return QObject::tr("The folder %1 could not be created.").arg(QDir::toNativeSeparators(folder));
    const QString target = FileOps::freeName(folder, info.completeBaseName() + options.suffix
                                                         + QLatin1Char('.') + format);
    QImageWriter writer(target, format.toLatin1());
    writer.setQuality(options.quality);
    if (!writer.write(FileOps::withoutText(image)))
        return QObject::tr("%1 could not be written: %2")
            .arg(QDir::toNativeSeparators(target), writer.errorString());
    if (written)
        *written = target;
    return {};
}

} // namespace Batch

struct ConvertDialog::Widgets
{
    QComboBox *format, *rotate;
    QSpinBox *quality, *longSide;
    QLineEdit *suffix;
    QLabel *folder;
};

ConvertDialog::ConvertDialog(const QString &defaultFolder, QWidget *parent)
    : QDialog(parent), w(new Widgets), m_folder(defaultFolder)
{
    setWindowTitle(tr("Convert, Resize or Rotate"));
    w->format = new QComboBox;
    w->format->addItem(tr("Keep each file's format"), QString());
    const auto writable = QImageWriter::supportedImageFormats();
    for (const char *name : {"jpg", "png", "webp", "bmp", "tiff"}) {
        if (writable.contains(name))
            w->format->addItem(QString::fromLatin1(name).toUpper(), QString::fromLatin1(name));
    }
    w->quality = new QSpinBox;
    w->quality->setRange(1, 100);
    w->quality->setValue(90);
    w->longSide = new QSpinBox;
    w->longSide->setRange(0, 100000);
    w->longSide->setSpecialValueText(tr("keep size"));
    w->longSide->setSuffix(tr(" px"));
    w->rotate = new QComboBox;
    w->rotate->addItems({tr("Do not rotate"), tr("90° clockwise"), tr("180°"), tr("90° counterclockwise")});
    w->suffix = new QLineEdit(QStringLiteral("-edited"));
    w->folder = new QLabel(QDir::toNativeSeparators(m_folder));
    w->folder->setWordWrap(true);
    auto *choose = new QPushButton(tr("Choose Folder…"));
    connect(choose, &QPushButton::clicked, this, [this] {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("Save Copies In"), m_folder);
        if (!chosen.isEmpty()) {
            m_folder = chosen;
            w->folder->setText(QDir::toNativeSeparators(chosen));
        }
    });
    auto *note = new QLabel(tr("Copies are written next to the choice below; the originals are never "
                               "changed. Copies carry no metadata, so location data is removed too."));
    note->setWordWrap(true);
    auto *form = new QFormLayout;
    form->addRow(tr("Format"), w->format);
    form->addRow(tr("Quality"), w->quality);
    form->addRow(tr("Longest side"), w->longSide);
    form->addRow(tr("Rotate"), w->rotate);
    form->addRow(tr("Name ending"), w->suffix);
    form->addRow(tr("Folder"), w->folder);
    form->addRow(QString(), choose);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(note);
    layout->addLayout(form);
    layout->addWidget(buttons);
}

Batch::ConvertOptions ConvertDialog::options() const
{
    Batch::ConvertOptions o;
    o.format = w->format->currentData().toString();
    o.quality = w->quality->value();
    o.longSide = w->longSide->value();
    o.rotate = w->rotate->currentIndex() * 90;
    o.folder = m_folder;
    o.suffix = w->suffix->text();
    return o;
}
