// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "imagefilter.h"

#include "extraformats.h"
#include "metadata.h"
#include "ratings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>

bool ImageFilter::isEmpty() const
{
    return name.isEmpty() && extensions.isEmpty() && !modifiedFrom.isValid() && !modifiedTo.isValid()
           && !capturedFrom.isValid() && !capturedTo.isValid() && minWidth == 0 && maxWidth == 0
           && minHeight == 0 && maxHeight == 0 && shape == Shape::Any && minBytes == 0
           && maxBytes == 0 && camera.isEmpty() && rating == Rating::Any;
}

bool ImageFilter::matchesRating(Rating rule, int stars)
{
    switch (rule) {
    case Rating::Any:
        return true;
    case Rating::Unrated:
        return stars == 0;
    case Rating::Rejected:
        return stars == Ratings::kRejected;
    case Rating::NotRejected:
        return stars != Ratings::kRejected;
    default:
        return stars >= int(rule) - int(Rating::AtLeast1) + 1;
    }
}

bool ImageFilter::matches(const QString &path) const
{
    const QFileInfo info(path);
    if (!name.isEmpty() && !info.fileName().contains(name, Qt::CaseInsensitive))
        return false;
    if (!extensions.isEmpty() && !extensions.contains(info.suffix().toLower()))
        return false;
    if (minBytes > 0 && info.size() < minBytes)
        return false;
    if (maxBytes > 0 && info.size() > maxBytes)
        return false;
    const QDate modified = info.lastModified().date();
    if ((modifiedFrom.isValid() && modified < modifiedFrom)
        || (modifiedTo.isValid() && modified > modifiedTo))
        return false;

    if (minWidth || maxWidth || minHeight || maxHeight || shape != Shape::Any) {
        const QSize size = ExtraFormats::pictureSize(path);
        if (!size.isValid())
            return false;
        if ((minWidth && size.width() < minWidth) || (maxWidth && size.width() > maxWidth)
            || (minHeight && size.height() < minHeight) || (maxHeight && size.height() > maxHeight))
            return false;
        if (shape == Shape::Landscape && size.width() <= size.height())
            return false;
        if (shape == Shape::Portrait && size.width() >= size.height())
            return false;
        if (shape == Shape::Square && size.width() != size.height())
            return false;
    }

    if (capturedFrom.isValid() || capturedTo.isValid() || !camera.isEmpty()) {
        const ExifSummary exif = readExifSummary(path);
        if (!camera.isEmpty() && !exif.camera.contains(camera, Qt::CaseInsensitive))
            return false;
        const QDate taken = exif.captured.isValid() ? exif.captured.date() : modified;
        if ((capturedFrom.isValid() && taken < capturedFrom)
            || (capturedTo.isValid() && taken > capturedTo))
            return false;
    }
    // Last: it may read a sidecar as well as the file.
    if (rating != Rating::Any && !matchesRating(rating, Ratings::read(path)))
        return false;
    return true;
}

QString ImageFilter::describe() const
{
    QStringList parts;
    if (!name.isEmpty())
        parts << QObject::tr("name contains \"%1\"").arg(name);
    if (!extensions.isEmpty())
        parts << extensions.join(QLatin1Char('/'));
    if (modifiedFrom.isValid() || modifiedTo.isValid())
        parts << QObject::tr("modified %1 to %2")
                     .arg(modifiedFrom.isValid() ? modifiedFrom.toString(Qt::ISODate) : QStringLiteral("…"),
                          modifiedTo.isValid() ? modifiedTo.toString(Qt::ISODate) : QStringLiteral("…"));
    if (capturedFrom.isValid() || capturedTo.isValid())
        parts << QObject::tr("taken %1 to %2")
                     .arg(capturedFrom.isValid() ? capturedFrom.toString(Qt::ISODate) : QStringLiteral("…"),
                          capturedTo.isValid() ? capturedTo.toString(Qt::ISODate) : QStringLiteral("…"));
    if (minWidth || maxWidth || minHeight || maxHeight)
        parts << QObject::tr("size limits");
    if (shape != Shape::Any)
        parts << (shape == Shape::Landscape ? QObject::tr("landscape")
                  : shape == Shape::Portrait ? QObject::tr("portrait")
                                             : QObject::tr("square"));
    if (minBytes || maxBytes)
        parts << QObject::tr("file size limits");
    if (!camera.isEmpty())
        parts << QObject::tr("camera \"%1\"").arg(camera);
    switch (rating) {
    case Rating::Any:
        break;
    case Rating::Unrated:
        parts << QObject::tr("unrated");
        break;
    case Rating::Rejected:
        parts << QObject::tr("rejected");
        break;
    case Rating::NotRejected:
        parts << QObject::tr("not rejected");
        break;
    default:
        parts << QObject::tr("%1 or more").arg(Xmp::describe(int(rating) - int(Rating::AtLeast1) + 1));
    }
    return parts.join(QStringLiteral(", "));
}

QString ImageFilter::toText() const
{
    QJsonObject o;
    o["name"] = name;
    o["extensions"] = extensions.join(QLatin1Char(' '));
    if (modifiedFrom.isValid()) o["modifiedFrom"] = modifiedFrom.toString(Qt::ISODate);
    if (modifiedTo.isValid()) o["modifiedTo"] = modifiedTo.toString(Qt::ISODate);
    if (capturedFrom.isValid()) o["capturedFrom"] = capturedFrom.toString(Qt::ISODate);
    if (capturedTo.isValid()) o["capturedTo"] = capturedTo.toString(Qt::ISODate);
    o["minWidth"] = minWidth; o["maxWidth"] = maxWidth;
    o["minHeight"] = minHeight; o["maxHeight"] = maxHeight;
    o["shape"] = int(shape);
    o["minBytes"] = double(minBytes); o["maxBytes"] = double(maxBytes);
    o["camera"] = camera;
    if (rating != Rating::Any)
        o["rating"] = int(rating);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

ImageFilter ImageFilter::fromText(const QString &text)
{
    ImageFilter f;
    const QJsonObject o = QJsonDocument::fromJson(text.toUtf8()).object();
    f.name = o["name"].toString();
    f.extensions = o["extensions"].toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    f.modifiedFrom = QDate::fromString(o["modifiedFrom"].toString(), Qt::ISODate);
    f.modifiedTo = QDate::fromString(o["modifiedTo"].toString(), Qt::ISODate);
    f.capturedFrom = QDate::fromString(o["capturedFrom"].toString(), Qt::ISODate);
    f.capturedTo = QDate::fromString(o["capturedTo"].toString(), Qt::ISODate);
    f.minWidth = o["minWidth"].toInt(); f.maxWidth = o["maxWidth"].toInt();
    f.minHeight = o["minHeight"].toInt(); f.maxHeight = o["maxHeight"].toInt();
    f.shape = Shape(qBound(0, o["shape"].toInt(), 3));
    f.minBytes = qint64(o["minBytes"].toDouble()); f.maxBytes = qint64(o["maxBytes"].toDouble());
    f.camera = o["camera"].toString();
    const int rating = o["rating"].toInt();
    f.rating = rating >= 0 && rating <= int(Rating::NotRejected) ? Rating(rating) : Rating::Any;
    return f;
}

QStringList filterFiles(const QStringList &files, const ImageFilter &filter, const std::atomic_bool *stop)
{
    if (filter.isEmpty())
        return files;
    QStringList kept;
    for (const QString &path : files) {
        if (stop && *stop)
            break;
        if (filter.matches(path))
            kept << path;
    }
    return kept;
}

// ---------------------------------------------------------------- dialog

struct FilterDialog::Widgets
{
    QLineEdit *name, *extensions, *camera;
    QCheckBox *useModified, *useCaptured, *subfolders;
    QDateEdit *modifiedFrom, *modifiedTo, *capturedFrom, *capturedTo;
    QSpinBox *minWidth, *maxWidth, *minHeight, *maxHeight, *minKb, *maxKb;
    QComboBox *shape, *rating, *saved;
};

FilterDialog::FilterDialog(const ImageFilter &current, bool subfolders, QWidget *parent)
    : QDialog(parent), w(new Widgets)
{
    setWindowTitle(tr("Filter and Search"));
    auto *form = new QFormLayout;
    w->name = new QLineEdit;
    w->extensions = new QLineEdit;
    w->extensions->setPlaceholderText(tr("jpg png webp"));
    w->camera = new QLineEdit;
    w->camera->setPlaceholderText(tr("part of make or model"));
    auto date = [] {
        auto *edit = new QDateEdit(QDate::currentDate());
        edit->setCalendarPopup(true);
        edit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
        return edit;
    };
    w->modifiedFrom = date(); w->modifiedTo = date();
    w->capturedFrom = date(); w->capturedTo = date();
    w->useModified = new QCheckBox(tr("Modified between"));
    w->useCaptured = new QCheckBox(tr("Taken between (EXIF date)"));
    auto range = [](QWidget *a, QWidget *b) {
        auto *row = new QHBoxLayout;
        row->addWidget(a);
        row->addWidget(b);
        return row;
    };
    auto spin = [](int high, const QString &suffix) {
        auto *box = new QSpinBox;
        box->setRange(0, high);
        box->setSpecialValueText(QObject::tr("any"));
        box->setSuffix(suffix);
        return box;
    };
    w->minWidth = spin(100000, tr(" px")); w->maxWidth = spin(100000, tr(" px"));
    w->minHeight = spin(100000, tr(" px")); w->maxHeight = spin(100000, tr(" px"));
    w->minKb = spin(10000000, tr(" KB")); w->maxKb = spin(10000000, tr(" KB"));
    w->shape = new QComboBox;
    w->shape->addItems({tr("Any shape"), tr("Landscape"), tr("Portrait"), tr("Square")});
    w->rating = new QComboBox;
    // In the order of ImageFilter::Rating.
    w->rating->addItems({tr("Any rating"), tr("★ or more"), tr("★★ or more"), tr("★★★ or more"),
                         tr("★★★★ or more"), tr("★★★★★"), tr("Unrated"), tr("Rejected"), tr("Not rejected")});
    w->rating->setAccessibleName(tr("Rating"));
    w->subfolders = new QCheckBox(tr("Search in subfolders too"));
    w->subfolders->setChecked(subfolders);

    w->modifiedFrom->setAccessibleName(tr("Modified from"));
    w->modifiedTo->setAccessibleName(tr("Modified to"));
    w->capturedFrom->setAccessibleName(tr("Taken from"));
    w->capturedTo->setAccessibleName(tr("Taken to"));
    w->minWidth->setAccessibleName(tr("Minimum width"));
    w->maxWidth->setAccessibleName(tr("Maximum width"));
    w->minHeight->setAccessibleName(tr("Minimum height"));
    w->maxHeight->setAccessibleName(tr("Maximum height"));
    w->minKb->setAccessibleName(tr("Minimum file size"));
    w->maxKb->setAccessibleName(tr("Maximum file size"));
    form->addRow(tr("Name contains"), w->name);
    form->addRow(tr("Extensions"), w->extensions);
    form->addRow(w->useModified, range(w->modifiedFrom, w->modifiedTo));
    form->addRow(w->useCaptured, range(w->capturedFrom, w->capturedTo));
    form->addRow(tr("Width"), range(w->minWidth, w->maxWidth));
    form->addRow(tr("Height"), range(w->minHeight, w->maxHeight));
    form->addRow(tr("File size"), range(w->minKb, w->maxKb));
    form->addRow(tr("Shape"), w->shape);
    form->addRow(tr("Camera"), w->camera);
    form->addRow(tr("Rating"), w->rating);
    form->addRow(w->subfolders);

    // Saved searches
    w->saved = new QComboBox;
    w->saved->setAccessibleName(tr("Saved searches"));
    auto refresh = [this] {
        w->saved->clear();
        w->saved->addItem(tr("Saved searches…"));
        QSettings settings;
        settings.beginGroup("searches");
        w->saved->addItems(settings.childKeys());
    };
    refresh();
    connect(w->saved, &QComboBox::activated, this, [this](int index) {
        if (index > 0)
            load(ImageFilter::fromText(QSettings().value("searches/" + w->saved->itemText(index)).toString()));
    });
    auto *save = new QPushButton(tr("Save Search…"));
    connect(save, &QPushButton::clicked, this, [this, refresh] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save Search"), tr("Name:"),
                                                   QLineEdit::Normal, QString(), &ok)
                                 .trimmed();
        if (!ok || name.isEmpty())
            return;
        QString key = name;
        key.replace(QLatin1Char('/'), QLatin1Char('-'));
        if (QSettings().contains("searches/" + key)
            && QMessageBox::question(this, tr("Save Search"),
                                     tr("A search named \"%1\" exists. Replace it?").arg(key),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                   != QMessageBox::Yes)
            return;
        QSettings().setValue("searches/" + key, filter().toText());
        refresh();
    });
    auto *remove = new QPushButton(tr("Delete Saved"));
    connect(remove, &QPushButton::clicked, this, [this, refresh] {
        if (w->saved->currentIndex() > 0) {
            QSettings().remove("searches/" + w->saved->currentText());
            refresh();
        }
    });
    auto *savedRow = new QHBoxLayout;
    savedRow->addWidget(w->saved, 1);
    savedRow->addWidget(save);
    savedRow->addWidget(remove);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                         | QDialogButtonBox::Reset);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, this,
            [this] { load(ImageFilter()); });
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(savedRow);
    layout->addLayout(form);
    layout->addWidget(buttons);
    load(current);
}

FilterDialog::~FilterDialog()
{
    delete w;
}

void FilterDialog::load(const ImageFilter &f)
{
    w->name->setText(f.name);
    w->extensions->setText(f.extensions.join(QLatin1Char(' ')));
    w->camera->setText(f.camera);
    w->useModified->setChecked(f.modifiedFrom.isValid() || f.modifiedTo.isValid());
    w->useCaptured->setChecked(f.capturedFrom.isValid() || f.capturedTo.isValid());
    const QDate today = QDate::currentDate();
    w->modifiedFrom->setDate(f.modifiedFrom.isValid() ? f.modifiedFrom : today.addYears(-1));
    w->modifiedTo->setDate(f.modifiedTo.isValid() ? f.modifiedTo : today);
    w->capturedFrom->setDate(f.capturedFrom.isValid() ? f.capturedFrom : today.addYears(-1));
    w->capturedTo->setDate(f.capturedTo.isValid() ? f.capturedTo : today);
    w->minWidth->setValue(f.minWidth); w->maxWidth->setValue(f.maxWidth);
    w->minHeight->setValue(f.minHeight); w->maxHeight->setValue(f.maxHeight);
    w->minKb->setValue(int(f.minBytes / 1024)); w->maxKb->setValue(int(f.maxBytes / 1024));
    w->shape->setCurrentIndex(int(f.shape));
    w->rating->setCurrentIndex(int(f.rating));
}

ImageFilter FilterDialog::filter() const
{
    ImageFilter f;
    f.name = w->name->text().trimmed();
    for (QString extension : w->extensions->text().split(QRegularExpression(QStringLiteral("[\\s,;]+")),
                                                         Qt::SkipEmptyParts)) {
        extension = extension.toLower();
        if (extension.startsWith(QLatin1Char('.')))
            extension.remove(0, 1);
        if (extension.startsWith(QStringLiteral("*.")))
            extension.remove(0, 2);
        f.extensions << extension;
    }
    f.camera = w->camera->text().trimmed();
    if (w->useModified->isChecked()) {
        f.modifiedFrom = w->modifiedFrom->date();
        f.modifiedTo = w->modifiedTo->date();
    }
    if (w->useCaptured->isChecked()) {
        f.capturedFrom = w->capturedFrom->date();
        f.capturedTo = w->capturedTo->date();
    }
    f.minWidth = w->minWidth->value(); f.maxWidth = w->maxWidth->value();
    f.minHeight = w->minHeight->value(); f.maxHeight = w->maxHeight->value();
    f.minBytes = qint64(w->minKb->value()) * 1024; f.maxBytes = qint64(w->maxKb->value()) * 1024;
    f.shape = ImageFilter::Shape(w->shape->currentIndex());
    f.rating = ImageFilter::Rating(w->rating->currentIndex());
    return f;
}

bool FilterDialog::includeSubfolders() const
{
    return w->subfolders->isChecked();
}
