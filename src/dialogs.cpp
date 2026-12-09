// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "dialogs.h"
#include "fileops.h"
#include "settings.h"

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
#include <QStackedWidget>
#include <QScrollBar>
#include <QScrollArea>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QPainter>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QThreadPool>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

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

namespace {
// The Preferences search field's keys: arrows choose a category, Enter goes into it,
// Esc clears the search before it closes the dialog.
class SearchKeys : public QObject
{
public:
    SearchKeys(QLineEdit *field, std::function<void(int)> step, std::function<void()> enter)
        : QObject(field), m_field(field), m_step(std::move(step)), m_enter(std::move(enter))
    {
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::KeyPress)
            return QObject::eventFilter(watched, event);
        switch (static_cast<QKeyEvent *>(event)->key()) {
        case Qt::Key_Down:
            m_step(1);
            return true;
        case Qt::Key_Up:
            m_step(-1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            m_enter();
            return true;
        case Qt::Key_Escape:
            if (!m_field->text().isEmpty()) {
                m_field->clear();
                return true;
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QLineEdit *m_field;
    std::function<void(int)> m_step;
    std::function<void()> m_enter;
};
} // namespace

SettingsDialog::SettingsDialog(const QList<QAction *> &commands, QWidget *parent)
    : QDialog(parent)
{
    // The commands by name, which is how people look for them.
    QList<QAction *> actions = commands;
    std::stable_sort(actions.begin(), actions.end(), [](const QAction *a, const QAction *b) {
        return QString(a->text()).remove('&').localeAwareCompare(QString(b->text()).remove('&')) < 0;
    });
    setWindowTitle(tr("Preferences"));
    resize(760, 540);
    const QSettings settings;

    // Categories on the left, one page each on the right, one search over all of them.
    auto *search = new QLineEdit;
    search->setObjectName(QStringLiteral("preferencesSearch"));
    search->setPlaceholderText(tr("Search settings and keys"));
    search->setAccessibleName(tr("Search settings and keys"));
    search->setClearButtonEnabled(true);
    auto *categories = new QListWidget;
    categories->setObjectName(QStringLiteral("categories"));
    categories->setAccessibleName(tr("Categories"));
    categories->setFixedWidth(176);
    categories->setFrameShape(QFrame::NoFrame);
    categories->setStyleSheet(QStringLiteral("QListWidget { background: transparent; }"
                                             "QListWidget::item { padding: 6px 8px; border-radius: 6px; }"
                                             "QListWidget::item:selected { background: palette(highlight);"
                                             " color: palette(highlighted-text); }"));
    auto *pages = new QStackedWidget;
    auto *nothing = new QLabel(tr("No setting or key matches."));
    nothing->setAlignment(Qt::AlignCenter);
    nothing->setObjectName(QStringLiteral("noMatch"));

    // Each row remembers its words, so the search can show only the rows that match.
    struct Row
    {
        QFormLayout *form;
        QList<int> rows;
        QString words;
    };
    QList<Row> rows;
    QList<QFormLayout *> forms;
    auto page = [&](const QString &title) {
        auto *content = new QWidget;
        auto *column = new QVBoxLayout(content);
        column->setContentsMargins(20, 12, 20, 12);
        auto *heading = new QLabel(title);
        QFont font = heading->font();
        font.setPointSizeF(font.pointSizeF() * 1.35);
        font.setWeight(QFont::DemiBold);
        heading->setFont(font);
        column->addWidget(heading);
        column->addSpacing(8);
        auto *form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
        form->setRowWrapPolicy(QFormLayout::DontWrapRows);
        form->setVerticalSpacing(10);
        column->addLayout(form);
        column->addStretch();
        auto *scroll = new QScrollArea;
        scroll->setWidget(content);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        pages->addWidget(scroll);
        new QListWidgetItem(title, categories);
        forms << form;
        return form;
    };
    // A row, with a line of explanation under it when the name alone does not say enough.
    auto add = [&](QFormLayout *form, const QString &label, QWidget *field, const QString &hint = QString()) {
        Row row{form, {}, label};
        if (auto *box = qobject_cast<QCheckBox *>(field)) {
            form->addRow(box);
            row.words += QLatin1Char(' ') + box->text();
        } else {
            form->addRow(label, field);
        }
        row.rows << form->rowCount() - 1;
        if (!hint.isEmpty()) {
            auto *note = new QLabel(hint);
            note->setWordWrap(true);
            note->setMinimumWidth(340); // wraps as a paragraph, not word by word
            note->setObjectName(QStringLiteral("hint"));
            QPalette quiet = note->palette();
            QColor text = quiet.color(QPalette::WindowText);
            text.setAlpha(150);
            quiet.setColor(QPalette::WindowText, text);
            note->setPalette(quiet);
            QFont small = note->font();
            small.setPointSizeF(small.pointSizeF() * 0.9);
            note->setFont(small);
            if (qobject_cast<QCheckBox *>(field)) {
                note->setContentsMargins(22, 0, 0, 0); // under the box's text
                form->addRow(note);
            } else {
                form->addRow(QString(), note);
            }
            row.rows << form->rowCount() - 1;
            row.words += QLatin1Char(' ') + hint;
        }
        rows << row;
    };
    // Each box is named after its setting's key, which is how it is stored on OK.
    auto spin = [&](QFormLayout *form, const QString &label, const Setting<int> &setting, int low,
                    int high, const QString &suffix, const QString &hint = QString()) {
        auto *box = new QSpinBox;
        box->setRange(low, high);
        box->setSuffix(suffix);
        box->setValue(setting.value());
        box->setObjectName(QLatin1String(setting.key));
        add(form, label, box, hint);
        return box;
    };
    auto check = [&](QFormLayout *form, const QString &label, const Setting<bool> &setting,
                     const QString &hint = QString()) {
        auto *box = new QCheckBox(label);
        box->setChecked(setting.value());
        box->setObjectName(QLatin1String(setting.key));
        add(form, QString(), box, hint);
        return box;
    };
    auto colorButton = [this](const QString &value) {
        auto *button = new QPushButton;
        button->setProperty("color", value);
        auto show = [button] {
            const QColor color(button->property("color").toString());
            if (color.isValid()) {
                QPixmap chip(14, 14);
                chip.fill(Qt::transparent);
                QPainter painter(&chip);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(QColor(128, 128, 128, 160));
                painter.setBrush(color);
                painter.drawRoundedRect(QRectF(0.5, 0.5, 13, 13), 3, 3);
                button->setIcon(QIcon(chip));
            } else {
                button->setIcon(QIcon());
            }
            button->setText(color.isValid() ? color.name() : tr("Choose…"));
        };
        show();
        connect(button, &QPushButton::clicked, this, [this, button, show] {
            const QColor chosen = QColorDialog::getColor(QColor(button->property("color").toString()), this);
            if (chosen.isValid()) {
                button->setProperty("color", chosen.name());
                show();
            }
        });
        return std::make_pair(button, std::function<void()>(show));
    };

    QList<QSpinBox *> spins;
    QList<QCheckBox *> checks;

    // Appearance
    QFormLayout *appearance = page(tr("Appearance"));
    auto *theme = new QComboBox;
    theme->addItems({tr("Follow system"), tr("Light"), tr("Dark")});
    theme->setCurrentIndex(Settings::theme.value());
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    add(appearance, tr("Theme"), theme);
#else
    theme->hide();
#endif
    const auto accentChoice = colorButton(Settings::accent.value());
    QPushButton *accent = accentChoice.first;
    const std::function<void()> showAccent = accentChoice.second;
    accent->setAccessibleName(tr("Accent color"));
    auto *accentReset = new QPushButton(tr("Use System"));
    accentReset->setAccessibleName(tr("Use the system accent color"));
    connect(accentReset, &QPushButton::clicked, this, [accent, showAccent] {
        accent->setProperty("color", QString());
        showAccent();
    });
    auto *accentRow = new QWidget;
    auto *accentLayout = new QHBoxLayout(accentRow);
    accentLayout->setContentsMargins(0, 0, 0, 0);
    accentLayout->addWidget(accent);
    accentLayout->addWidget(accentReset);
    add(appearance, tr("Accent color"), accentRow);
    auto *background = new QComboBox;
    background->addItems({tr("Theme"), tr("Light"), tr("Dark"), tr("Checkerboard"), tr("Custom")});
    background->setCurrentIndex(Settings::background.value());
    add(appearance, tr("Background"), background);
    QPushButton *color = colorButton(Settings::backgroundColor.value()).first;
    color->setAccessibleName(tr("Custom background color"));
    connect(color, &QPushButton::clicked, background, [background] { background->setCurrentIndex(4); });
    add(appearance, tr("Custom color"), color, tr("Used when the background is Custom."));
    spins << spin(appearance, tr("Border around the image"), Settings::border, 0, 12, tr(" px"));

    // Viewing
    QFormLayout *viewing = page(tr("Viewing"));
    checks << check(viewing, tr("Trackpad scrolling moves the image"), Settings::scrollPans,
                    tr("Zoom with Ctrl or ⌘ and scroll, or by pinching."))
           << check(viewing, tr("Show scroll bars when the image is larger than the window"), Settings::scrollBars)
           << check(viewing, tr("Fade from one image to the next"), Settings::fade,
                    tr("A short fade while browsing. Off in power saving and low memory modes."))
           << check(viewing, tr("Animate zooming"), Settings::animatedZoom)
           << check(viewing, tr("Remember the zoom level between runs"), Settings::rememberZoom)
           << check(viewing, tr("Info line: file name"), Settings::infoName)
           << check(viewing, tr("Info line: image size in pixels"), Settings::infoDimensions)
           << check(viewing, tr("Info line: file size"), Settings::infoFileSize)
           << check(viewing, tr("Info line: color under the pointer"), Settings::infoPixel)
           << check(viewing, tr("Info line: position in the folder"), Settings::infoPosition)
           << check(viewing, tr("Info line: zoom level"), Settings::infoZoom)
           << check(viewing, tr("Info line: page, frame, tilt, selection and filters"), Settings::infoDetails);

    checks << check(viewing, tr("Show pictures in the File List"), Settings::thumbnails,
                    tr("Small previews next to the file names. Off: names only, and nothing is decoded for the list."))
           << check(viewing, tr("Apply color correction to the pictures in the File List"),
                    Settings::colorVisionThumbnails,
                    tr("Uses the correction set under View > Color Vision, and its simulation."));

    // Slideshow
    QFormLayout *slideshow = page(tr("Slideshow"));
    spins << spin(slideshow, tr("Interval"), Settings::slideshowInterval, 1, 3600, tr(" s"));
    checks << check(slideshow, tr("Full screen"), Settings::slideshowFullScreen)
           << check(slideshow, tr("Loop at the end"), Settings::slideshowLoop)
           << check(slideshow, tr("Random order"), Settings::slideshowRandom)
           << check(slideshow, tr("Fade between images"), Settings::slideshowFade)
           << check(slideshow, tr("Show the file name"), Settings::slideshowName);

    // Files
    QFormLayout *files = page(tr("Files"));
    checks << check(files, tr("Confirm before moving to the trash"), Settings::confirmTrash,
                    tr("Ctrl+Z puts a trashed file back either way."));
    auto *editor = new QLineEdit(Settings::editor.value());
    editor->setPlaceholderText(tr("Program name or path"));
    editor->setMinimumWidth(260);
    add(files, tr("External editor"), editor, tr("Used by Edit with External Program."));

    // Startup
    QFormLayout *startup = page(tr("Startup"));
    checks << check(startup, tr("Reopen the last image"), Settings::reopen)
           << check(startup, tr("Restore windows and tabs"), Settings::restoreTabs,
                    tr("As they were at the last change."))
           << check(startup, tr("Open new files in the running window"), Settings::singleInstance,
                    tr("Instead of a new window for each file opened from outside."))
           << check(startup, tr("Open each file from outside in a new window"), Settings::newWindowPerOpen,
                    tr("Files opened from Finder, Explorer or another program. Wins over the option above."));

    // Performance
    QFormLayout *performance = page(tr("Performance"));
    spins << spin(performance, tr("Image cache"), Settings::cacheImages, 0, 4096, tr(" MB"),
                  tr("Decoded images kept for going back and forth."));
    checks << check(performance, tr("Preload neighboring images"), Settings::preload)
           << check(performance, tr("Low memory mode"), Settings::lowMemory, tr("A small cache and no preloading."))
           << check(performance, tr("Power saving mode"), Settings::powerSaving,
                    tr("No animations, and a pause while the window is in the background."));

    // Tools
    QFormLayout *toolsPage = page(tr("Tools"));
    spins << spin(toolsPage, tr("Similar-image tolerance"), Settings::similarity, 0, 20, QString(),
                  tr("How many of the 64 comparison bits may differ. Higher finds more, and less alike, images."));

    // Keyboard: every command with its keys; search finds by name or by key.
    QFormLayout *keyboard = page(tr("Keyboard"));
    auto *table = new QTableWidget(actions.size(), 2);
    table->setObjectName(QStringLiteral("shortcutTable"));
    table->setAccessibleName(tr("Keyboard shortcuts"));
    table->setHorizontalHeaderLabels({tr("Command"), tr("Keys")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    table->setColumnWidth(1, 200);
    table->verticalHeader()->hide();
    table->setShowGrid(false);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setMinimumHeight(340);
    QList<QKeySequenceEdit *> edits;
    for (int row = 0; row < actions.size(); ++row) {
        QString name = actions[row]->text();
        name.remove('&');
        auto *item = new QTableWidgetItem(name);
        item->setFlags(Qt::ItemIsEnabled);
        table->setItem(row, 0, item);
        auto *edit = new QKeySequenceEdit(actions[row]->shortcut());
        edit->setAccessibleName(tr("Shortcut for %1").arg(name));
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
        edit->setClearButtonEnabled(true);
#endif
        table->setCellWidget(row, 1, edit);
        edits << edit;
    }
    auto *conflictNote = new QLabel;
    conflictNote->setObjectName(QStringLiteral("conflict"));
    conflictNote->setWordWrap(true);
    QPalette warn = conflictNote->palette();
    warn.setColor(QPalette::WindowText, QColor(220, 70, 60));
    conflictNote->setPalette(warn);
    auto *resetKeys = new QPushButton(tr("Reset All Keys"));
    resetKeys->setObjectName(QStringLiteral("resetKeys"));
    auto *keySearch = new QLineEdit;
    keySearch->setObjectName(QStringLiteral("shortcutSearch"));
    keySearch->setPlaceholderText(tr("Find a command or a key"));
    keySearch->setAccessibleName(tr("Find a shortcut"));
    keySearch->setClearButtonEnabled(true);
    keyboard->addRow(keySearch);
    keyboard->addRow(table);
    keyboard->addRow(conflictNote);
    keyboard->addRow(resetKeys);
    const int keyboardPage = forms.size() - 1;

    // What the keys would be if accepted now: an untouched action keeps all its defaults.
    auto chosenKeys = [=] {
        QList<QPair<QString, QList<QKeySequence>>> chosen;
        for (int row = 0; row < actions.size(); ++row) {
            const bool changed = edits[row]->keySequence() != actions[row]->shortcut();
            chosen.append({table->item(row, 0)->text(),
                           changed ? QList<QKeySequence>{edits[row]->keySequence()} : actions[row]->shortcuts()});
        }
        return chosen;
    };
    auto checkKeys = [=] {
        conflictNote->setText(conflict(chosenKeys()));
        conflictNote->setVisible(!conflictNote->text().isEmpty());
    };
    for (QKeySequenceEdit *edit : std::as_const(edits)) {
        connect(edit, &QKeySequenceEdit::keySequenceChanged, this, checkKeys);
        // Changed keys stand out.
        const int row = int(edits.indexOf(edit));
        connect(edit, &QKeySequenceEdit::keySequenceChanged, this, [=](const QKeySequence &keys) {
            QFont font = table->item(row, 0)->font();
            font.setBold(keys != actions[row]->shortcut());
            table->item(row, 0)->setFont(font);
        });
    }
    connect(resetKeys, &QPushButton::clicked, this, [=] {
        for (int row = 0; row < actions.size(); ++row) {
            const auto defaults = actions[row]->property("defaults").value<QList<QKeySequence>>();
            edits[row]->setKeySequence(defaults.isEmpty() ? QKeySequence() : defaults.first());
        }
    });
    checkKeys();

    // The search: rows that match stay, categories with nothing left go.
    auto filter = [=](const QString &text) {
        const QString wanted = text.trimmed();
        QList<bool> found(forms.size(), wanted.isEmpty());
        for (const Row &row : rows) {
            const bool match = wanted.isEmpty() || row.words.contains(wanted, Qt::CaseInsensitive);
            for (int index : row.rows)
                row.form->setRowVisible(index, match);
            found[forms.indexOf(row.form)] = found[forms.indexOf(row.form)] || match;
        }
        // The search over all pages decides whether the page stays; the one on the page also
        // narrows its list.
        const QString own = keySearch->text().trimmed();
        auto matches = [=](int row, const QString &text) {
            return text.isEmpty() || table->item(row, 0)->text().contains(text, Qt::CaseInsensitive)
                   || edits[row]->keySequence().toString(QKeySequence::NativeText).contains(text, Qt::CaseInsensitive);
        };
        for (int row = 0; row < actions.size(); ++row) {
            const bool match = matches(row, wanted);
            table->setRowHidden(row, !(match && matches(row, own)));
            found[keyboardPage] = found[keyboardPage] || match;
        }
        for (int page = 0; page < forms.size(); ++page)
            categories->item(page)->setHidden(!found[page]);
        const bool any = found.contains(true);
        nothing->setVisible(!any);
        pages->setVisible(any);
        if (any && categories->currentItem() && categories->currentItem()->isHidden())
            categories->setCurrentRow(int(found.indexOf(true)));
    };
    connect(search, &QLineEdit::textChanged, this, filter);
    connect(keySearch, &QLineEdit::textChanged, this, [=] { filter(search->text()); });
    connect(categories, &QListWidget::currentRowChanged, this, [pages](int row) {
        if (row >= 0) {
            pages->setCurrentIndex(row);
            Settings::preferencesPage.set(row);
        }
    });
    categories->setCurrentRow(qBound(0, Settings::preferencesPage.value(), int(forms.size()) - 1));

    // Keys: typing searches, ↑ ↓ choose the category, Enter goes into it, Esc clears first.
    // Ctrl+Tab and Ctrl+Shift+Tab move between categories from anywhere.
    auto step = [categories](int direction) {
        int row = categories->currentRow();
        for (int tries = 0; tries < categories->count(); ++tries) {
            row = (row + direction + categories->count()) % categories->count();
            if (!categories->item(row)->isHidden()) {
                categories->setCurrentRow(row);
                return;
            }
        }
    };
    for (const auto &[keys, direction] : {std::pair{QKeySequence(Qt::CTRL | Qt::Key_Tab), 1},
                                          std::pair{QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), -1}}) {
        auto *shortcut = new QShortcut(keys, this);
        connect(shortcut, &QShortcut::activated, this, [step, direction = direction] { step(direction); });
    }
    auto *searchKeys = new SearchKeys(search, step, [pages] {
        // Into the page: its first control that is shown.
        if (QWidget *page = pages->currentWidget()) {
            for (QWidget *child : page->findChildren<QWidget *>()) {
                if (child->isVisible() && child->focusPolicy() & Qt::TabFocus
                    && !qobject_cast<QScrollArea *>(child) && !qobject_cast<QScrollBar *>(child)) {
                    child->setFocus(Qt::TabFocusReason);
                    return;
                }
            }
        }
    });
    search->installEventFilter(searchKeys);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                         | QDialogButtonBox::RestoreDefaults);
    auto *side = new QVBoxLayout;
    side->addWidget(search);
    side->addWidget(categories);
    auto *body = new QHBoxLayout;
    body->addLayout(side);
    body->addWidget(pages, 1);
    body->addWidget(nothing, 1);
    nothing->hide();
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(body, 1);
    layout->addWidget(buttons);
    setTabOrder(search, categories);
    search->setFocus();

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, windowTitle(), tr("Reset all settings to defaults?"))
            != QMessageBox::Yes)
            return;
        QSettings store;
        for (const char *group : {"view", "slideshow", "cache", "confirm", "shortcuts", "memory", "tools",
                                  "external", "animation", "formats", "ui", "color", "colorVision", "browse",
                                  "sort", "warn", "print"})
            store.remove(group);
        // Startup choices only: the saved windows and the last image are not preferences.
        for (const char *key : {"reopen", "restoreTabs", "singleInstance", "newWindowPerOpen"})
            store.remove(QStringLiteral("session/") + QLatin1String(key));
        accept();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, [=] {
        const QString problem = conflict(chosenKeys());
        if (!problem.isEmpty()) {
            categories->setCurrentRow(keyboardPage);
            QMessageBox::warning(this, windowTitle(), problem);
            return;
        }
        QSettings store;
        Settings::theme.set(theme->currentIndex());
        Settings::background.set(background->currentIndex());
        Settings::backgroundColor.set(color->property("color").toString());
        Settings::accent.set(accent->property("color").toString());
        Settings::editor.set(editor->text().trimmed());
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
    QList<QPair<QTreeWidgetItem *, QString>> rows;
    for (const QStringList &group : groups) {
        auto *parentItem = new QTreeWidgetItem(tree, {tr("Group %1").arg(++number)});
        for (const QString &path : group) {
            auto *item = new QTreeWidgetItem(parentItem, {QDir::toNativeSeparators(path), QString(), QString()});
            item->setData(0, Qt::UserRole, path);
            item->setCheckState(0, Qt::Unchecked);
            rows.append({item, path});
        }
        parentItem->setExpanded(true);
    }
    // Sizes and dimensions come from the files, so they are read off the GUI thread.
    if (!rows.isEmpty()) {
        QPointer<QTreeWidget> guard(tree);
        QThreadPool::globalInstance()->start([guard, rows] {
            for (const auto &[item, path] : rows) {
                if (!guard)
                    return;
                const QSize size = ExtraFormats::pictureSize(path);
                const QString bytes = QLocale().formattedDataSize(QFileInfo(path).size());
                const QString dimensions = QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
                QMetaObject::invokeMethod(guard.data(), [guard, item, bytes, dimensions] {
                    if (!guard)
                        return;
                    item->setText(1, bytes); // the items live as long as the tree
                    item->setText(2, dimensions);
                }, Qt::QueuedConnection);
            }
        });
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
        if (ticked.isEmpty())
            return;
        // The main window asks, moves in the background with progress, and can undo.
        QStringList paths;
        for (const QTreeWidgetItem *item : std::as_const(ticked))
            paths << item->data(0, Qt::UserRole).toString();
        emit trashRequested(paths); // the window closes this if it goes ahead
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
            if (view->hasImage() && view->path() == result.path) {
                view->replacePixels(result.image, result.display); // the full picture, same zoom and place
                return;
            }
            view->setImage(result);
            caption->setText(QStringLiteral("%1   %2 × %3   %4")
                                 .arg(info.fileName())
                                 .arg(result.size().width())
                                 .arg(result.size().height())
                                 .arg(QLocale().formattedDataSize(info.size())));
        });
        // A reduced picture to begin with; the full one when the zoom needs it.
        const QString file = paths[i];
        connect(view, &ImageView::fullResolutionNeeded, loader, [loader, file] { loader->load(file); });
        loader->load(file, QSize(2560, 2560));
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
    if (second.size() == first.size()) // nothing to fit: no second pass over every pixel
        return second.convertToFormat(QImage::Format_ARGB32_Premultiplied);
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
    // Neither depends on the controls: made once, not at every move of a slider.
    m_fitted = fitted(m_first, m_second);
    m_mean = meanDifference(m_first, m_fitted);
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
    case 0: shown = blend(m_first, m_fitted, m_opacity->value() / 100.0); break;
    case 1: shown = difference(m_first, m_fitted, m_gain->value()); break;
    case 2: shown = m_first; break;
    default: shown = m_fitted; break;
    }
    LoadResult result;
    result.image = shown;
    result.fullSize = shown.size();
    ImageLoader::attachDisplay(result); // color vision, as in the window
    m_view->setImage(result);
    const double percent = m_mean;
    m_info->setText(tr("1: %1 (%2 × %3)   2: %4 (%5 × %6)   Mean difference: %7%")
                        .arg(m_names[0]).arg(m_first.width()).arg(m_first.height())
                        .arg(m_names[1]).arg(m_second.width()).arg(m_second.height())
                        .arg(percent, 0, 'f', 2));
}
