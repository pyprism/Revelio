// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Browsing aids: file list, filter and search, favorites, settings transfer,
// image format list, memory modes.

#include "mainwindow.h"
#include "settings.h"

#include "dialogs.h"
#include "extraformats.h"
#include "settingsio.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QLibraryInfo>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QStatusBar>

#include <algorithm>

void MainWindow::createBrowseExtras(QMenu *file, QMenu *edit, QMenu *view, QMenu *go,
                                    QMenu *favorites, QMenu *tools)
{
    using K = QKeySequence;
    Q_UNUSED(edit)

    // File list: click to go to an image, Ctrl/Shift click to select several.
    m_fileList = new QListWidget;
    m_fileList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_fileList->setUniformItemSizes(true);
    m_fileList->setTextElideMode(Qt::ElideMiddle);
    m_fileList->setIconSize(QSize(36, 36));
    m_fileList->setFocusPolicy(Qt::ClickFocus); // arrow keys stay with navigation
    m_fileList->setAccessibleName(tr("File list"));
    m_fileListDock = new QDockWidget(tr("File List"), this);
    m_fileListDock->setObjectName(QStringLiteral("filelist"));
    m_fileListDock->setWidget(m_fileList);
    addDockWidget(Qt::LeftDockWidgetArea, m_fileListDock);
    m_fileListDock->hide();
    connect(m_fileListDock, &QDockWidget::visibilityChanged, this, [this] { refreshFileList(); });
    auto go_to = [this](QListWidgetItem *item) {
        if (!item || m_updatingList)
            return;
        if (m_playlist.select(item->data(Qt::UserRole).toString())) {
            m_stepDirection = 0;
            showCurrent();
        }
    };
    connect(m_fileList, &QListWidget::itemClicked, this, [this, go_to](QListWidgetItem *item) {
        // A click that only extends the selection does not change the image.
        if (!(QApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::MetaModifier)))
            go_to(item);
    });
    connect(m_fileList, &QListWidget::itemActivated, this, go_to);
    QAction *listAction = m_fileListDock->toggleViewAction();
    listAction->setObjectName(QStringLiteral("fileList"));
    listAction->setText(tr("File &List"));
    listAction->setShortcuts({K(Qt::Key_B), K(Qt::CTRL | Qt::Key_L)});
    listAction->setProperty("defaults", QVariant::fromValue(QList<K>{K(Qt::Key_B), K(Qt::CTRL | Qt::Key_L)}));
    addAction(listAction);
    view->addAction(listAction);
    m_commands << listAction;
    auto *gridAction = new QAction(tr("File List as &Thumbnails"), this);
    gridAction->setObjectName(QStringLiteral("fileListGrid"));
    gridAction->setCheckable(true);
    gridAction->setChecked(Settings::fileListGrid.value());
    gridAction->setShortcut(K(Qt::SHIFT | Qt::Key_B));
    gridAction->setProperty("defaults", QVariant::fromValue(QList<K>{K(Qt::SHIFT | Qt::Key_B)}));
    connect(gridAction, &QAction::toggled, this, [this](bool on) {
        Settings::fileListGrid.set(on);
        setFileListGrid(on);
        if (on && !m_fileListDock->isVisible())
            m_fileListDock->show();
    });
    addAction(gridAction);
    view->addAction(gridAction);
    m_commands << gridAction;

    // Filter and search
    command(go, "advancedFilter", tr("&Filter and Search…"), {K(Qt::CTRL | Qt::ALT | Qt::Key_F)},
            [this] { editFilter(); });
    command(go, "clearFilters", tr("&Clear All Filters"), {}, [this] {
        m_playlist.setFilter(QString());
        Settings::filter.reset();
        if (!m_imageFilter.isEmpty()) {
            m_imageFilter = ImageFilter();
            rescan();
        } else {
            showCurrent();
        }
    });

    // Favorites
    m_favoritesMenu = favorites;
    connect(favorites, &QMenu::aboutToShow, this, &MainWindow::fillFavoritesMenu);

    // Settings
    file->addSeparator();
    command(file, "exportSettings", tr("Export Settin&gs…"), {}, [this] { exportSettings(); });
    command(file, "importSettings", tr("Import Setti&ngs…"), {}, [this] { importSettings(); });

    // Tools
    command(tools, "formats", tr("Image &Formats…"), {}, [this] { showFormats(); });
    command(tools, "externalEditor", tr("Edit with E&xternal Program"), {K(Qt::CTRL | Qt::Key_E)},
            [this] { editExternally(); });

    // The saved name filter comes back with the next run.
    const QString saved = Settings::filter.value();
    if (!saved.isEmpty())
        m_playlist.setFilter(saved);

    // Idle or in the background: give memory back, and rest animations.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (!m_lowMemory && !m_powerSaving)
            return;
        if (state != Qt::ApplicationActive) {
            releaseMemory();
            if (m_powerSaving && m_view->isAnimated() && !m_view->isAnimationPaused()) {
                m_view->togglePause();
                m_pausedForPower = true;
            }
        } else if (m_pausedForPower) {
            m_pausedForPower = false;
            if (m_view->isAnimated() && m_view->isAnimationPaused())
                m_view->togglePause();
        }
    });
}

void MainWindow::applyMemoryMode()
{
    m_lowMemory = Settings::lowMemory.value();
    m_powerSaving = Settings::powerSaving.value();
    int limit = Settings::cacheImages.value();
    // Never let the cache take more than an eighth of the installed memory.
    if (const qint64 installed = SettingsIO::physicalMemory(); installed > 0)
        limit = int(qMin<qint64>(limit, installed / (8 * 1024 * 1024)));
    if (m_lowMemory)
        limit = qMin(limit, 48);
    m_pipeline.setCacheLimit(limit);
    m_thumbs.setMaxCost(qMax(1, limit / 4) * 1024); // thumbnails may take a quarter of it, in KiB
    m_pipeline.setPreload(Settings::preload.value() && !m_lowMemory && !m_powerSaving);
    m_view->setAnimatedZoom(Settings::animatedZoom.value() && !m_powerSaving);
}

// ---------------------------------------------------------------- file list

void MainWindow::refreshFileList()
{
    if (!m_fileList || !m_fileListDock->isVisible())
        return;
    const QStringList files = m_playlist.files();
    m_updatingList = true;
    if (files != m_listed) {
        QPixmap blank(m_fileList->iconSize());
        blank.fill(Qt::transparent);
        const QIcon placeholder(blank);
        const bool pictures = Settings::thumbnails.value();
        const auto makeItem = [&](const QString &path) {
            const Thumbnail *kept = pictures ? m_thumbs.object(path) : nullptr;
            const QPixmap *cached = kept && !kept->pixmap.isNull() ? &kept->pixmap : nullptr;
            auto *item = new QListWidgetItem(cached ? QIcon(*cached) : pictures ? placeholder : QIcon(),
                                             QFileInfo(path).fileName());
            item->setData(Qt::UserRole, path);
            item->setData(Qt::UserRole + 1, cached != nullptr);
            item->setToolTip(QDir::toNativeSeparators(path));
            return item;
        };
        // Files taken out or put in (a trashed file, a new one in the folder) change the rows
        // they concern; the rest of a long list is left as it is.
        bool changed = false;
        if (!m_listed.isEmpty() && !files.isEmpty() && files.size() != m_listed.size()
            && m_fileList->count() == m_listed.size()) {
            const bool removing = files.size() < m_listed.size();
            const QStringList &longer = removing ? m_listed : files, &shorter = removing ? files : m_listed;
            QList<int> extra; // rows of the longer list that the shorter one lacks
            int matched = 0;
            for (int i = 0; i < longer.size(); ++i) {
                if (matched < shorter.size() && longer.at(i) == shorter.at(matched))
                    ++matched;
                else
                    extra << i;
            }
            if (matched == shorter.size()) {
                changed = true;
                if (removing) {
                    for (int k = extra.size() - 1; k >= 0; --k)
                        delete m_fileList->takeItem(extra.at(k));
                } else {
                    for (int row : std::as_const(extra))
                        m_fileList->insertItem(row, makeItem(files.at(row)));
                }
                m_thumbFullPass = true;
            }
        }
        if (!changed) {
            m_fileList->clear();
            for (const QString &path : files)
                m_fileList->addItem(makeItem(path));
            m_thumbFullPass = true;
        }
        m_listed = files;
    }
    if (!m_thumbTimer.isActive()) // not pushed back by every status update
        m_thumbTimer.start(); // the thumbnails of the rows in sight
    const int index = m_playlist.index();
    if (index >= 0 && index < m_fileList->count()
        && m_fileList->selectedItems().size() <= 1) {
        m_fileList->setCurrentRow(index, QItemSelectionModel::ClearAndSelect);
        m_fileList->scrollToItem(m_fileList->item(index));
    }
    m_updatingList = false;
}

QStringList MainWindow::selectedPaths() const
{
    QStringList paths;
    if (m_fileList && m_fileListDock->isVisible()) {
        const auto items = m_fileList->selectedItems();
        for (const QListWidgetItem *item : items)
            paths << item->data(Qt::UserRole).toString();
        // Keep the playlist order, whatever order the clicks came in.
        const QStringList order = m_playlist.files();
        QHash<QString, int> position; // looked up once, not searched for in every comparison
        position.reserve(order.size());
        for (int i = 0; i < order.size(); ++i)
            position.insert(order.at(i), i);
        std::sort(paths.begin(), paths.end(), [&position](const QString &a, const QString &b) {
            return position.value(a, -1) < position.value(b, -1);
        });
    }
    if (paths.isEmpty() && !m_shownPath.isEmpty())
        paths << m_shownPath;
    return paths;
}

void MainWindow::openCollection(const QStringList &files, const QString &title, const QString &current)
{
    QStringList present;
    for (const QString &path : files) {
        if (QFileInfo::exists(path))
            present << path;
    }
    if (present.isEmpty()) {
        notify(tr("None of these files exist."), 4000);
        return;
    }
    cancelPendingWork();
    m_directory.clear();
    m_playlist.clear();
    m_playlist.set(present, present.contains(current) ? current : present.first());
    watch(QString());
    m_stepDirection = 0;
    showCurrent();
    notify(title, 4000);
}

// ---------------------------------------------------------------- filter

void MainWindow::editFilter()
{
    if (m_directory.isEmpty()) {
        notify(tr("Filters apply when a folder is open."), 4000);
        return;
    }
    const auto resume = holdStill();
    FilterDialog dialog(m_imageFilter, m_options.recursive, this);
    if (dialog.exec() == QDialog::Accepted) {
        m_imageFilter = dialog.filter();
        if (dialog.includeSubfolders() != m_options.recursive)
            setRecursive(dialog.includeSubfolders()); // scans
        else
            scan(m_directory, QString());
        notify(m_imageFilter.isEmpty() ? tr("Filter cleared.")
                                                         : tr("Filter: %1").arg(m_imageFilter.describe()),
                                 5000);
    }
    resume();
}

// ---------------------------------------------------------------- favorites

void MainWindow::addFavorite(const QString &path)
{
    if (path.isEmpty())
        return;
    QStringList items = Settings::favorites.value();
    if (!items.contains(path))
        items << path;
    Settings::favorites.set(items);
    notify(tr("Added to favorites."), 3000);
}

void MainWindow::fillFavoritesMenu()
{
    QMenu *menu = m_favoritesMenu;
    menu->clear();
    const QStringList items = Settings::favorites.value();

    QAction *addImage = menu->addAction(tr("Add This &Image"));
    addImage->setEnabled(!m_shownPath.isEmpty());
    connect(addImage, &QAction::triggered, this, [this] { addFavorite(m_shownPath); });
    QAction *addFolder = menu->addAction(tr("Add This &Folder"));
    addFolder->setEnabled(!m_directory.isEmpty());
    connect(addFolder, &QAction::triggered, this, [this] { addFavorite(m_directory); });
    menu->addSeparator();

    QStringList images;
    for (const QString &item : items) {
        const bool folder = QFileInfo(item).isDir();
        const QString name = QFileInfo(item).fileName().isEmpty() ? item : QFileInfo(item).fileName();
        QAction *action = menu->addAction((folder ? tr("[Folder] %1") : QStringLiteral("%1")).arg(name));
        action->setToolTip(QDir::toNativeSeparators(item));
        action->setEnabled(QFileInfo::exists(item));
        connect(action, &QAction::triggered, this, [this, item] { open({item}); });
        if (!folder && QFileInfo::exists(item))
            images << item;
    }
    if (items.isEmpty())
        menu->addAction(tr("No favorites yet"))->setEnabled(false);
    menu->addSeparator();
    QAction *collection = menu->addAction(tr("Open Favorite Images as a &Collection"));
    collection->setEnabled(!images.isEmpty());
    connect(collection, &QAction::triggered, this,
            [this, images] { openCollection(images, tr("Favorites")); });
    QMenu *remove = menu->addMenu(tr("&Remove"));
    remove->setEnabled(!items.isEmpty());
    for (const QString &item : items) {
        QAction *action = remove->addAction(QFileInfo(item).fileName().isEmpty()
                                                ? item : QFileInfo(item).fileName());
        action->setToolTip(QDir::toNativeSeparators(item));
        connect(action, &QAction::triggered, this, [item] {
            QStringList list = Settings::favorites.value();
            list.removeAll(item);
            Settings::favorites.set(list);
        });
    }
}

// ---------------------------------------------------------------- settings

void MainWindow::exportSettings()
{
    const QString target = QFileDialog::getSaveFileName(this, tr("Export Settings"),
                                                        QStringLiteral("revelio-settings.ini"),
                                                        tr("Settings (*.ini)"));
    if (target.isEmpty())
        return;
    const QString error = SettingsIO::exportSettings(target);
    if (!error.isEmpty())
        QMessageBox::warning(this, tr("Export Settings"), error);
    else
        notify(tr("Settings exported."), 4000);
}

void MainWindow::importSettings()
{
    const QString source = QFileDialog::getOpenFileName(this, tr("Import Settings"), QString(),
                                                        tr("Settings (*.ini);;All files (*)"));
    if (source.isEmpty())
        return;
    const QString error = SettingsIO::importSettings(source);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Import Settings"), error);
        return;
    }
    applySettings();
    notify(tr("Settings imported."), 4000);
}

// ---------------------------------------------------------------- formats

void MainWindow::showFormats()
{
    QString text;
    text += tr("Qt %1 (built with %2)\n").arg(QString::fromLatin1(qVersion()),
                                              QStringLiteral(QT_VERSION_STR));
    text += tr("Plugin folders:\n");
    const QStringList folders = QCoreApplication::libraryPaths();
    QStringList found;
    for (const QString &folder : folders) {
        text += QStringLiteral("  %1\n").arg(QDir::toNativeSeparators(folder));
        const QDir plugins(QDir(folder).filePath(QStringLiteral("imageformats")));
        const QStringList entries = plugins.entryList(QDir::Files);
        for (const QString &entry : entries)
            found << entry;
    }
    text += tr("Image plugins found: %1\n").arg(found.isEmpty() ? tr("none") : found.join(QStringLiteral(", ")));
    // WebP and TIFF come from the Qt Image Formats add-on.
    auto formats = QImageReader::supportedImageFormats();
    // The formats read by other means (system codecs, libraries, readers of our own).
    for (const QString &suffix : ExtraFormats::suffixes()) {
        if (!formats.contains(suffix.toLatin1()))
            formats.append(suffix.toLatin1());
    }
    text += tr("Other sources of formats: %1\n").arg(ExtraFormats::describe());
    const QStringList extra{"webp", "tiff", "tif", "heic", "heif", "avif", "jxl"};
    QStringList missing;
    for (const QString &name : extra) {
        if (!formats.contains(name.toLatin1()))
            missing << name;
    }
    if (!missing.isEmpty())
        text += tr("Not available in this build: %1. Install the Qt Image Formats add-on, or a "
                   "plugin for these formats.\n").arg(missing.join(QStringLiteral(", ")));
    if (!m_lastDecodeError.isEmpty())
        text += tr("\nLast image that could not be read:\n  %1\n").arg(m_lastDecodeError);

    FormatsDialog dialog(formats, Playlist::disabledFormats(), text, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QSet<QByteArray> off = dialog.disabled();
    Playlist::setDisabledFormats(off);
    QStringList names;
    for (const QByteArray &format : off)
        names << QString::fromLatin1(format);
    Settings::disabledFormats.set(names);
    rescan();
}

void MainWindow::editExternally()
{
    if (m_shownPath.isEmpty())
        return;
    QString program = Settings::editor.value();
    if (program.isEmpty()) {
        program = QFileDialog::getOpenFileName(this, tr("Choose an Editor"));
        if (program.isEmpty())
            return;
        Settings::editor.set(program);
    }
    bool started = false;
#ifdef Q_OS_MACOS
    // An application is a folder ending in .app: it is opened, not run.
    if (program.endsWith(QLatin1String(".app"), Qt::CaseInsensitive) && QFileInfo(program).isDir())
        started = QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-a"), program, m_shownPath});
    else
#endif
        started = QProcess::startDetached(program, {m_shownPath});
    if (!started)
        QMessageBox::warning(this, tr("External Editor"),
                             tr("Could not start %1. Check the program in the preferences.")
                                 .arg(QDir::toNativeSeparators(program)));
}
