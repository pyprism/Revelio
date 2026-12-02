// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "dialogs.h"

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
#include <QHash>
#include <QHeaderView>
#include <QImageReader>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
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
        spin(tr("Image cache"), "cache/images", 192, 0, 4096, tr(" MB"))};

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
        check(tr("Preload neighboring images"), "cache/preload", true),
        check(tr("Loop slideshow"), "slideshow/loop", true),
        check(tr("Random slideshow order"), "slideshow/random", false),
        check(tr("Full screen slideshow"), "slideshow/fullScreen", true),
        check(tr("Show file name during slideshow"), "slideshow/name", false),
        check(tr("Confirm before moving to trash"), "confirm/trash", false),
        check(tr("Reopen the last image on start"), "session/reopen", false),
        check(tr("Open new files in the running window"), "session/singleInstance", false)};

    auto *table = new QTableWidget(actions.size(), 2);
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
        for (const char *group : {"view", "slideshow", "cache", "confirm", "session", "shortcuts"})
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
            const QSize size = QImageReader(path).size(); // reads the header only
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
