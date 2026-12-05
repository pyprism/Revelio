// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "dialogs.h"

#include "extraformats.h"
#include "imageloader.h"
#include "imageview.h"

#include <QAction>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QImageReader>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QPainter>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

QString SettingsDialog::conflict(const QList<QPair<QString, QList<QKeySequence>>> &shortcuts)
{
    QHash<QString, QString> owners;
    for (const auto &[name, keys] : shortcuts) {
        for (const QKeySequence &key : keys) {
            if (key.isEmpty())
                continue;
            const QString text = key.toString(QKeySequence::PortableText);
            if (owners.contains(text) && owners.value(text) != name)
                return tr("%1 is used by both \"%2\" and \"%3\".")
                    .arg(key.toString(QKeySequence::NativeText), owners.value(text), name);
            owners.insert(text, name);
        }
    }
    return {};
}

SettingsDialog::SettingsDialog(const QList<QAction *> &actions, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Preferences"));
    resize(520, 480);
    const QSettings settings;

    auto *general = new QWidget;
    auto *form = new QFormLayout(general);

    auto *theme = new QComboBox;
    theme->addItems({tr("Follow system"), tr("Light"), tr("Dark")});
    theme->setCurrentIndex(settings.value("view/theme", 0).toInt());
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    form->addRow(tr("Theme"), theme);
#endif

    auto *background = new QComboBox;
    background->addItems({tr("Theme"), tr("Light"), tr("Dark"), tr("Checkerboard"), tr("Custom")});
    background->setCurrentIndex(settings.value("view/background", 0).toInt());
    auto *color = new QPushButton(tr("Choose…"));
    color->setProperty("color", settings.value("view/backgroundColor", QStringLiteral("#404040")));
    connect(color, &QPushButton::clicked, this, [this, color, background] {
        const QColor chosen =
            QColorDialog::getColor(QColor(color->property("color").toString()), this);
        if (chosen.isValid()) {
            color->setProperty("color", chosen.name());
            background->setCurrentIndex(4);
        }
    });
    form->addRow(tr("Background"), background);
    form->addRow(tr("Custom color"), color);

    auto spin = [&](const QString &label, const QString &key, int fallback, int low, int high,
                    const QString &suffix) {
        auto *box = new QSpinBox;
        box->setRange(low, high);
        box->setSuffix(suffix);
        box->setValue(settings.value(key, fallback).toInt());
        box->setObjectName(key);
        form->addRow(label, box);
        return box;
    };
    const QList<QSpinBox *> spins{
        spin(tr("Slideshow interval"), "slideshow/interval", 5, 1, 3600, tr(" s")),
        spin(tr("Image cache"), "cache/images", 192, 0, 4096, tr(" MB")),
        spin(tr("Border around the image"), "view/border", 0, 0, 12, tr(" px")),
        spin(tr("Similar-image tolerance"), "tools/similarity", 6, 0, 20, QString())};
    spins.at(3)->setToolTip(tr("How many of the 64 comparison bits may differ. Higher finds "
                               "more, and less alike, images."));

    auto *accent = new QPushButton(tr("Choose…"));
    accent->setProperty("color", settings.value("view/accent").toString());
    connect(accent, &QPushButton::clicked, this, [this, accent] {
        const QColor chosen = QColorDialog::getColor(QColor(accent->property("color").toString()), this);
        if (chosen.isValid())
            accent->setProperty("color", chosen.name());
    });
    auto *accentReset = new QPushButton(tr("System"));
    connect(accentReset, &QPushButton::clicked, this, [accent] { accent->setProperty("color", QString()); });
    auto *accentRow = new QHBoxLayout;
    accentRow->addWidget(accent);
    accentRow->addWidget(accentReset);
    form->addRow(tr("Accent color"), accentRow);

    auto *editor = new QLineEdit(settings.value("external/editor").toString());
    editor->setPlaceholderText(tr("Program to open the image with (Tools menu)"));
    form->addRow(tr("External editor"), editor);

    auto check = [&](const QString &label, const QString &key, bool fallback) {
        auto *box = new QCheckBox(label);
        box->setChecked(settings.value(key, fallback).toBool());
        box->setObjectName(key);
        form->addRow(box);
        return box;
    };
    const QList<QCheckBox *> checks{
        check(tr("Trackpad scrolling moves the image (Ctrl/Cmd + scroll zooms)"), "view/scrollPans",
              false),
        check(tr("Show scroll bars when the image is larger than the window"), "view/scrollBars",
              false),
        check(tr("Animate zooming"), "view/animatedZoom", false),
        check(tr("Remember the zoom level between runs"), "view/rememberZoom", false),
        check(tr("Fade between slideshow images"), "slideshow/fade", false),
        check(tr("Low memory mode (small cache, no preloading)"), "memory/low", false),
        check(tr("Power saving mode (no animations, pause when in the background)"), "memory/power",
              false),
        check(tr("Preload neighboring images"), "cache/preload", true),
        check(tr("Loop slideshow"), "slideshow/loop", true),
        check(tr("Random slideshow order"), "slideshow/random", false),
        check(tr("Full screen slideshow"), "slideshow/fullScreen", true),
        check(tr("Show file name during slideshow"), "slideshow/name", false),
        check(tr("Confirm before moving to trash"), "confirm/trash", false),
        check(tr("Reopen the last image on start"), "session/reopen", false),
        check(tr("Restore windows and tabs on start (as they were at the last change)"),
              "session/restoreTabs", false),
        check(tr("Open new files in the running window"), "session/singleInstance", false)};

    auto *table = new QTableWidget(actions.size(), 2);
    table->setAccessibleName(tr("Keyboard shortcuts"));
    table->setHorizontalHeaderLabels({tr("Action"), tr("Shortcut")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    QList<QKeySequenceEdit *> edits;
    for (int row = 0; row < actions.size(); ++row) {
        QString name = actions[row]->text();
        name.remove('&');
        auto *item = new QTableWidgetItem(name);
        item->setFlags(Qt::ItemIsEnabled);
        table->setItem(row, 0, item);
        auto *edit = new QKeySequenceEdit(actions[row]->shortcut());
        edit->setAccessibleName(tr("Shortcut for %1").arg(name));
        table->setCellWidget(row, 1, edit);
        edits << edit;
    }

    auto *tabs = new QTabWidget;
    tabs->addTab(general, tr("General"));
    tabs->addTab(table, tr("Shortcuts"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                         | QDialogButtonBox::RestoreDefaults);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), tr("Reset all settings to defaults?"))
            != QMessageBox::Yes)
            return;
        QSettings store;
        for (const char *group : {"view", "slideshow", "cache", "confirm", "session", "shortcuts",
                                  "memory", "tools", "external", "animation", "formats"})
            store.remove(group);
        accept();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, [=] {
        // An untouched action keeps all of its default keys.
        QList<QPair<QString, QList<QKeySequence>>> chosen;
        for (int row = 0; row < actions.size(); ++row) {
            const bool changed = edits[row]->keySequence() != actions[row]->shortcut();
            chosen.append({table->item(row, 0)->text(),
                           changed ? QList<QKeySequence>{edits[row]->keySequence()}
                                   : actions[row]->shortcuts()});
        }
        const QString problem = conflict(chosen);
        if (!problem.isEmpty()) {
            QMessageBox::warning(this, windowTitle(), problem);
            return;
        }
        QSettings store;
        store.setValue("view/theme", theme->currentIndex());
        store.setValue("view/background", background->currentIndex());
        store.setValue("view/backgroundColor", color->property("color"));
        store.setValue("view/accent", accent->property("color"));
        store.setValue("external/editor", editor->text().trimmed());
        for (QSpinBox *box : spins)
            store.setValue(box->objectName(), box->value());
        for (QCheckBox *box : checks)
            store.setValue(box->objectName(), box->isChecked());
        for (int row = 0; row < actions.size(); ++row) {
            if (edits[row]->keySequence() != actions[row]->shortcut())
                store.setValue("shortcuts/" + actions[row]->objectName(),
                               edits[row]->keySequence().toString(QKeySequence::PortableText));
        }
        accept();
    });
}

DuplicatesDialog::DuplicatesDialog(const Duplicates::Groups &groups, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Duplicate Review"));
    resize(640, 420);
    auto *tree = new QTreeWidget;
    tree->setHeaderLabels({tr("File"), tr("Size"), tr("Dimensions")});
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    int number = 0;
    for (const QStringList &group : groups) {
        auto *parentItem = new QTreeWidgetItem(tree, {tr("Group %1").arg(++number)});
        for (const QString &path : group) {
            const QSize size = ExtraFormats::pictureSize(path);
            auto *item = new QTreeWidgetItem(parentItem,
                {QDir::toNativeSeparators(path),
                 QLocale().formattedDataSize(QFileInfo(path).size()),
                 QStringLiteral("%1 × %2").arg(size.width()).arg(size.height())});
            item->setData(0, Qt::UserRole, path);
            item->setCheckState(0, Qt::Unchecked);
        }
        parentItem->setExpanded(true);
    }
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        const QString path = item->data(0, Qt::UserRole).toString();
        if (!path.isEmpty())
            emit openRequested(path);
    });

    auto *label = new QLabel(groups.isEmpty()
                                 ? tr("No duplicates found.")
                                 : tr("Tick the files to remove. Double-click to view one."));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *trash = buttons->addButton(tr("Move Ticked to Trash"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(trash, &QPushButton::clicked, this, [this, tree] {
        QList<QTreeWidgetItem *> ticked;
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            QTreeWidgetItem *group = tree->topLevelItem(g);
            for (int i = 0; i < group->childCount(); ++i) {
                if (group->child(i)->checkState(0) == Qt::Checked)
                    ticked << group->child(i);
            }
        }
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            QTreeWidgetItem *group = tree->topLevelItem(g);
            int remaining = group->childCount();
            for (int i = 0; i < group->childCount(); ++i)
                remaining -= group->child(i)->checkState(0) == Qt::Checked;
            if (group->childCount() > 0 && remaining == 0) {
                QMessageBox::warning(this, windowTitle(),
                                     tr("Leave at least one file of %1 unticked.").arg(group->text(0)));
                return;
            }
        }
        if (ticked.isEmpty()
            || QMessageBox::question(this, windowTitle(),
                                     tr("Move %n file(s) to the trash?", nullptr, ticked.size()))
                   != QMessageBox::Yes)
            return;
        QStringList failed;
        for (QTreeWidgetItem *item : std::as_const(ticked)) {
            const QString path = item->data(0, Qt::UserRole).toString();
            if (QFile::moveToTrash(path))
                delete item;
            else
                failed << QDir::toNativeSeparators(path);
        }
        if (!failed.isEmpty())
            QMessageBox::warning(this, windowTitle(),
                                 tr("Could not move to the trash:\n%1").arg(failed.join('\n')));
    });

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(label);
    layout->addWidget(tree);
    layout->addWidget(buttons);
}

CompareDialog::CompareDialog(const QString &left, const QString &right, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Compare"));
    resize(1000, 600);
    auto *grid = new QGridLayout(this);
    auto *linked = new QCheckBox(tr("Synchronize zoom and pan"));
    linked->setChecked(true);

    QList<ImageView *> views;
    const QStringList paths{left, right};
    for (int i = 0; i < 2; ++i) {
        auto *view = new ImageView;
        auto *loader = new ImageLoader(this);
        const QFileInfo info(paths[i]);
        auto *caption = new QLabel(info.fileName());
        connect(loader, &ImageLoader::loaded, this, [view, caption, info](const LoadResult &result) {
            view->setImage(result);
            caption->setText(QStringLiteral("%1   %2 × %3   %4")
                                 .arg(info.fileName())
                                 .arg(result.size().width())
                                 .arg(result.size().height())
                                 .arg(QLocale().formattedDataSize(info.size())));
        });
        loader->load(paths[i]);
        grid->addWidget(caption, 0, i);
        grid->addWidget(view, 1, i);
        grid->setColumnStretch(i, 1);
        views << view;
    }
    for (int i = 0; i < 2; ++i) {
        ImageView *source = views[i];
        ImageView *target = views[1 - i];
        connect(source, &ImageView::zoomChanged, this, [source, target, linked] {
            if (linked->isChecked() && source->hasImage() && target->hasImage())
                target->syncFrom(*source);
        });
    }
    grid->setRowStretch(1, 1);
    grid->addWidget(linked, 2, 0, 1, 2);
}

FormatsDialog::FormatsDialog(const QList<QByteArray> &formats, const QSet<QByteArray> &disabled,
                             const QString &diagnostics, QWidget *parent)
    : QDialog(parent)
    , m_list(new QListWidget)
{
    setWindowTitle(tr("Image Formats"));
    resize(560, 520);
    auto *intro = new QLabel(tr("Untick a format to hide its files. Formats missing here need a Qt "
                                "image plugin that was not found; see the details below."));
    intro->setWordWrap(true);
    for (const QByteArray &format : formats) {
        auto *item = new QListWidgetItem(QStringLiteral("*.") + QString::fromLatin1(format), m_list);
        item->setData(Qt::UserRole, format);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(disabled.contains(format) ? Qt::Unchecked : Qt::Checked);
    }
    m_list->setAccessibleName(tr("Formats"));
    auto *details = new QPlainTextEdit(diagnostics);
    details->setReadOnly(true);
    details->setAccessibleName(tr("Plugin details"));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_list, 2);
    layout->addWidget(details, 1);
    layout->addWidget(buttons);
}

QSet<QByteArray> FormatsDialog::disabled() const
{
    QSet<QByteArray> off;
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->checkState() != Qt::Checked)
            off.insert(m_list->item(i)->data(Qt::UserRole).toByteArray());
    }
    return off;
}

namespace {
// The second image scaled to the first one's size (keeping its shape) on a
// transparent background.
QImage fitted(const QImage &first, const QImage &second)
{
    QImage out(first.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    const QSize size = second.size().scaled(first.size(), Qt::KeepAspectRatio);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRect(QPoint((first.width() - size.width()) / 2,
                                   (first.height() - size.height()) / 2), size), second);
    return out;
}
}

QImage OverlayDialog::blend(const QImage &first, const QImage &second, double opacity)
{
    QImage out = first.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&out);
    painter.setOpacity(qBound(0.0, opacity, 1.0));
    painter.drawImage(QPoint(), fitted(first, second));
    return out;
}

QImage OverlayDialog::difference(const QImage &first, const QImage &second, int gain)
{
    QImage a = first.convertToFormat(QImage::Format_RGB32);
    const QImage b = fitted(first, second).convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < a.height(); ++y) {
        QRgb *pa = reinterpret_cast<QRgb *>(a.scanLine(y));
        const QRgb *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            auto channel = [gain](int u, int v) { return qMin(255, qAbs(u - v) * gain); };
            pa[x] = qRgb(channel(qRed(pa[x]), qRed(pb[x])), channel(qGreen(pa[x]), qGreen(pb[x])),
                         channel(qBlue(pa[x]), qBlue(pb[x])));
        }
    }
    return a;
}

double OverlayDialog::meanDifference(const QImage &first, const QImage &second)
{
    const QImage a = first.convertToFormat(QImage::Format_RGB32);
    const QImage b = fitted(first, second).convertToFormat(QImage::Format_RGB32);
    if (a.isNull())
        return 0.0;
    quint64 total = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *pa = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x)
            total += quint64(qAbs(qRed(pa[x]) - qRed(pb[x])) + qAbs(qGreen(pa[x]) - qGreen(pb[x]))
                             + qAbs(qBlue(pa[x]) - qBlue(pb[x])));
    }
    return 100.0 * double(total) / (3.0 * 255.0 * double(a.width()) * a.height());
}

OverlayDialog::OverlayDialog(const QImage &first, const QString &firstName, const QImage &second,
                             const QString &secondName, QWidget *parent)
    : QDialog(parent), m_first(first), m_second(second)
    , m_view(new ImageView), m_mode(new QComboBox), m_opacity(new QSlider(Qt::Horizontal))
    , m_gain(new QSpinBox), m_info(new QLabel)
{
    m_names[0] = firstName;
    m_names[1] = secondName;
    setWindowTitle(tr("Overlay"));
    resize(900, 650);
    m_mode->addItems({tr("Blend"), tr("Difference"), tr("First image"), tr("Second image")});
    m_mode->setAccessibleName(tr("Overlay mode"));
    m_opacity->setRange(0, 100);
    m_opacity->setValue(50);
    m_opacity->setAccessibleName(tr("Opacity of the second image"));
    m_gain->setRange(1, 16);
    m_gain->setValue(4);
    m_gain->setPrefix(tr("Gain ×"));
    m_gain->setAccessibleName(tr("Difference gain"));
    m_gain->setToolTip(tr("Brightens small differences"));
    auto *bar = new QHBoxLayout;
    bar->addWidget(m_mode);
    bar->addWidget(new QLabel(tr("Opacity")));
    bar->addWidget(m_opacity, 1);
    bar->addWidget(m_gain);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(bar);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_info);
    connect(m_mode, &QComboBox::currentIndexChanged, this, &OverlayDialog::refresh);
    connect(m_opacity, &QSlider::valueChanged, this, &OverlayDialog::refresh);
    connect(m_gain, &QSpinBox::valueChanged, this, &OverlayDialog::refresh);
    // Space flips between the two images.
    auto *flip = new QShortcut(QKeySequence(Qt::Key_Space), this);
    connect(flip, &QShortcut::activated, this, [this] {
        m_mode->setCurrentIndex(m_mode->currentIndex() == 2 ? 3 : 2);
    });
    refresh();
    m_view->setViewLocked(true); // later changes keep the zoom and position
}

void OverlayDialog::refresh()
{
    const int mode = m_mode->currentIndex();
    m_opacity->setEnabled(mode == 0);
    m_gain->setEnabled(mode == 1);
    QImage shown;
    switch (mode) {
    case 0: shown = blend(m_first, m_second, m_opacity->value() / 100.0); break;
    case 1: shown = difference(m_first, m_second, m_gain->value()); break;
    case 2: shown = m_first; break;
    default: shown = fitted(m_first, m_second); break;
    }
    LoadResult result;
    result.image = shown;
    result.fullSize = shown.size();
    m_view->setImage(result);
    const double percent = meanDifference(m_first, m_second);
    m_info->setText(tr("1: %1 (%2 × %3)   2: %4 (%5 × %6)   Mean difference: %7%")
                        .arg(m_names[0]).arg(m_first.width()).arg(m_first.height())
                        .arg(m_names[1]).arg(m_second.width()).arg(m_second.height())
                        .arg(percent, 0, 'f', 2));
}
