// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// The interface around the image: floating controls, messages on the image, the start
// screen, the command palette, the shortcut sheet and moving between panes.

#include "mainwindow.h"

#include "ui/commandpalette.h"
#include "ui/controlbar.h"
#include "ui/overlay.h"
#include "ui/shortcutsheet.h"
#include "ui/startscreen.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QStatusBar>
#include <QTabBar>
#include <QTreeView>
#include <QTreeWidget>

namespace {

// In a list or tree that has the focus, these keys move in it instead of changing the
// image (the window's own keys for them). Left and Right still change the image.
class PaneKeys : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::ShortcutOverride) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier))
                return QObject::eventFilter(watched, event);
            switch (key->key()) {
            case Qt::Key_Up:
            case Qt::Key_Down:
            case Qt::Key_Home:
            case Qt::Key_End:
            case Qt::Key_PageUp:
            case Qt::Key_PageDown:
            case Qt::Key_Return:
            case Qt::Key_Enter:
                event->accept();
                return true;
            case Qt::Key_Left:
            case Qt::Key_Right:
                // Across the thumbnail grid, and in and out of the Information sections.
                if (auto *list = qobject_cast<QListView *>(watched); (list && list->viewMode() == QListView::IconMode)
                                                                     || qobject_cast<QTreeView *>(watched)) {
                    event->accept();
                    return true;
                }
                break;
            case Qt::Key_Plus:
            case Qt::Key_Minus:
            case Qt::Key_Asterisk:
                // In a tree they open and fold sections (elsewhere they zoom).
                if (qobject_cast<QTreeView *>(watched)) {
                    event->accept();
                    return true;
                }
                break;
            default:
                break;
            }
        } else if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            auto *view = qobject_cast<QAbstractItemView *>(watched);
            if (view && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && view->currentIndex().isValid()) {
                emit view->activated(view->currentIndex());
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }
};

QString plainText(const QAction *action)
{
    QString text = action->text();
    return text.remove(QLatin1Char('&')).remove(QStringLiteral("…")).trimmed();
}

} // namespace

void MainWindow::createChrome()
{
    auto lookup = [this](const QString &id) { return findChild<QAction *>(id); };

    m_toast = new Toast(m_view);
    m_controls = new ControlBar(
        m_view, lookup, [this](double percent) { m_view->setZoomPercent(percent); },
        [this] { return menuBar()->actions(); });
    m_controls->setPinned(QSettings().value("ui/pinControls", false).toBool());
    m_start = new StartScreen(m_view, lookup, [this](const QString &path) { open({path}); });
    m_palette = new CommandPalette(centralWidget());
    m_sheet = new ShortcutSheet(centralWidget());
    connect(m_palette, &CommandPalette::ran, this, [](const QString &id) {
        QSettings settings;
        QStringList recent = settings.value("ui/recentCommands").toStringList();
        recent.removeAll(id);
        recent.prepend(id);
        settings.setValue("ui/recentCommands", recent.mid(0, 8));
    });

    // The info line: what is shown, quietly, under the image.
    m_fileInfo = new QLabel;
    m_fileInfo->setObjectName(QStringLiteral("fileInfo"));
    statusBar()->insertWidget(0, m_fileInfo);
    statusBar()->setSizeGripEnabled(false);
    // Clear of the window's rounded corners (large on macOS), labels and messages alike.
#ifdef Q_OS_MACOS
    constexpr int kInset = 16;
#else
    constexpr int kInset = 8;
#endif
    statusBar()->setContentsMargins(kInset, 0, kInset, 0);
    statusBar()->setStyleSheet(QStringLiteral("QStatusBar::item { border: none; }"));
    statusBar()->setVisible(QSettings().value("ui/infoLine", true).toBool());

    // Keyboard reach of the panels: they take the focus from F6 (not from a click, which
    // would take the arrow keys away from the image), and keep their keys while they have it.
    auto *keys = new PaneKeys(this);
    for (QWidget *pane : std::initializer_list<QWidget *>{m_metadata, m_fileList, m_tabBar}) {
        if (!pane)
            continue;
        if (pane->focusPolicy() == Qt::NoFocus)
            pane->setFocusPolicy(Qt::TabFocus);
        pane->installEventFilter(keys);
    }
    if (auto *search = m_metadataDock->findChild<QLineEdit *>())
        search->setFocusPolicy(Qt::StrongFocus);
    // Enter on a property copies its value, as a double-click does.
    connect(m_metadata, &QTreeWidget::itemActivated, this, &MainWindow::activateProperty);

    // Zooming from the keyboard says how far, when the controls do not show it.
    for (const char *id : {"zoomIn", "zoomOut", "actualSize", "fit", "fitWidth", "fitHeight"}) {
        if (QAction *action = findChild<QAction *>(QString::fromLatin1(id))) {
            connect(action, &QAction::triggered, this, [this] {
                QTimer::singleShot(160, this, [this] {
                    if (m_view->hasImage() && !m_controls->isRevealed())
                        m_toast->showMessage(tr("Zoom %1%").arg(qRound(m_view->zoom() * 100)));
                });
            });
        }
    }
    // The pixel readout belongs to close inspection: the Information panel or the loupe.
    connect(m_metadataDock, &QDockWidget::visibilityChanged, this, [this] { updateChrome(); });
    if (QAction *loupe = findChild<QAction *>(QStringLiteral("loupe")))
        connect(loupe, &QAction::toggled, this, [this] { updateChrome(); });

    arrangeMenus();
    createPanelChrome();
    updateChrome();
}

void MainWindow::arrangeMenus()
{
    // Each menu by its commands' names; "" is a separator, "@name" a submenu. Commands
    // are created where their code is; here they are put where people look for them.
    struct Menu
    {
        QString title;
        QStringList items;
    };
    const QList<Menu> layout{
        {tr("&File"),
         {"open", "openFolder", "openUrl", "@recentMenu", "openInNewTab", "", "newWindow", "newTab", "",
          "saveCopy", "print", "reload", "", "rename", "copyTo", "moveTo", "newFolder", "trash", "delete", "",
          "reveal", "openExternal", "externalEditor", "openMap", "", "closeImage", "closeTab", "closeWindow",
          "", "quit"}},
        {tr("&Edit"),
         {"undoFile", "", "copyImage", "copyFile", "copyPath", "copyName", "copyColor", "paste", "",
          "selectAll", "invertSelection", "", "preferences", "importSettings", "exportSettings"}},
        {tr("&View"),
         {"fit", "fitWidth", "fitHeight", "actualSize", "zoomIn", "zoomOut", "zoomTo", "integerZoom",
          "lockView", "@panMenu", "", "information", "histogram", "fileList", "fileListGrid", "", "fullScreen", "slideshow",
          "", "pinControls", "infoLine"}},
        {tr("&Image"),
         {"rotateRight", "rotateLeft", "rotateHalf", "tilt", "flipH", "flipV", "resetTransform",
          "showOriginal", "", "loupe", "clipping", "@guidesMenu", "clearSelection", "colorManagement", "",
          "@animationMenu"}},
        {tr("&Go"),
         {"previous", "next", "first", "last", "random", "jump", "parent", "", "nextTab", "previousTab", "",
          "@favoritesMenu", "", "@sortMenu", "recursive", "hiddenFiles", "wrap", "shuffle", "", "filter",
          "advancedFilter", "clearFilters"}},
        {tr("&Tools"),
         {"compare", "compareEdited", "overlay", "toggleLast", "", "duplicates", "similar", "", "@batchMenu",
          "shareResized", "exportList", "", "formats"}},
        {tr("&Window"), {"borderless", "onTop", "", "nextPane", "previousPane"}},
        {tr("&Help"), {"commands", "shortcuts", "", "commandLineTool", "about"}},
    };

    // The menus of before stay as owners of their actions; they leave the menu bar.
    menuBar()->clear();
    for (const Menu &spec : layout) {
        QMenu *menu = menuBar()->addMenu(spec.title);
        bool separate = false;
        for (const QString &item : spec.items) {
            if (item.isEmpty()) {
                separate = !menu->isEmpty();
                continue;
            }
            QAction *entry = nullptr;
            if (item.startsWith(QLatin1Char('@'))) {
                if (QMenu *sub = findChild<QMenu *>(item.mid(1)))
                    entry = sub->menuAction();
            } else {
                entry = findChild<QAction *>(item);
            }
            if (!entry)
                continue; // a command this platform or build does not have
            if (separate)
                menu->addSeparator();
            separate = false;
            menu->addAction(entry);
        }
    }
}

// ---------------------------------------------------------------- Information panel

namespace {
enum Section { FileSection, ImageSection, CameraSection, LocationSection, OtherSection };

// Which section a row belongs in: the facts people look for first get their own.
Section sectionOf(const QString &label)
{
    static const QStringList file{QObject::tr("Name"), QObject::tr("Folder"), QObject::tr("File size"),
                                  QObject::tr("Type"), QObject::tr("Modified")};
    static const QStringList image{QObject::tr("Dimensions"), QObject::tr("Aspect ratio"), QObject::tr("Megapixels"),
                                   QObject::tr("Bits per pixel"), QObject::tr("Channels"), QObject::tr("Pages"),
                                   QObject::tr("Color profile")};
    if (file.contains(label))
        return FileSection;
    if (image.contains(label))
        return ImageSection;
    if (label == QObject::tr("Location") || label.startsWith(QLatin1String("GPS")))
        return LocationSection;
    // Exiv2's names for what the camera recorded.
    static const QStringList camera{"make", "model", "lens", "exposure time", "exposure program",
                                    "exposure bias", "fnumber", "f-number", "aperture", "iso", "focal length",
                                    "flash", "white balance", "metering", "date and time (original)"};
    const QString lower = label.toLower();
    for (const QString &word : camera) {
        if (lower.startsWith(word))
            return CameraSection;
    }
    return OtherSection;
}
} // namespace

void MainWindow::fillInformation(const MetadataRows &rows)
{
    m_metadata->clear();
    const QStringList titles{tr("File"), tr("Image"), tr("Camera"), tr("Location"), tr("All Metadata")};
    QList<QTreeWidgetItem *> sections;
    for (const QString &title : titles) {
        auto *section = new QTreeWidgetItem({title});
        section->setFirstColumnSpanned(true);
        section->setFlags(Qt::ItemIsEnabled);
        QFont font = section->font(0);
        font.setWeight(QFont::DemiBold);
        section->setFont(0, font);
        sections << section;
    }
    QSet<QString> seen; // Exif and XMP often say the same: once is enough up front
    for (const auto &row : rows) {
        Section section = sectionOf(row.first);
        if ((section == CameraSection || section == LocationSection) && seen.contains(row.first))
            section = OtherSection;
        seen.insert(row.first);
        new QTreeWidgetItem(sections.at(section), {row.first, row.second});
    }
    if (sections.at(LocationSection)->childCount() > 0) {
        auto *map = new QTreeWidgetItem(sections.at(LocationSection), {tr("Show on a Map…")});
        map->setData(0, Qt::UserRole, QStringLiteral("openMap"));
        map->setToolTip(0, tr("Opens the place in your web browser, after asking"));
    }
    for (QTreeWidgetItem *section : std::as_const(sections)) {
        if (section->childCount() == 0) {
            delete section;
            continue;
        }
        m_metadata->addTopLevelItem(section);
        section->setExpanded(section != sections.constLast()); // the long tail starts folded
    }
    if (auto *search = m_metadataDock->findChild<QLineEdit *>(); search && !search->text().isEmpty())
        filterInformation(search->text());
}

void MainWindow::filterInformation(const QString &text)
{
    const bool searching = !text.isEmpty();
    for (int s = 0; s < m_metadata->topLevelItemCount(); ++s) {
        QTreeWidgetItem *section = m_metadata->topLevelItem(s);
        int shown = 0;
        for (int i = 0; i < section->childCount(); ++i) {
            QTreeWidgetItem *row = section->child(i);
            const bool match = !searching || row->text(0).contains(text, Qt::CaseInsensitive)
                               || row->text(1).contains(text, Qt::CaseInsensitive);
            row->setHidden(!match);
            shown += match ? 1 : 0;
        }
        section->setHidden(shown == 0);
        section->setExpanded(searching || section->text(0) != tr("All Metadata"));
    }
}

void MainWindow::activateProperty(QTreeWidgetItem *item)
{
    if (!item || !item->parent())
        return; // a section's title
    const QString command = item->data(0, Qt::UserRole).toString();
    if (!command.isEmpty()) {
        if (QAction *action = findChild<QAction *>(command))
            action->trigger();
        return;
    }
    QApplication::clipboard()->setText(item->text(1));
    notify(tr("Copied %1").arg(item->text(0)));
}

void MainWindow::notify(const QString &text, int milliseconds)
{
    // On the image only: a status bar message would cover the info line.
    if (m_toast && !text.isEmpty())
        m_toast->showMessage(text, Toast::Kind::Info, milliseconds);
}

void MainWindow::clearNotice()
{
    if (m_toast)
        m_toast->conceal();
}

void MainWindow::updateChrome()
{
    if (!m_controls)
        return;
    const bool image = m_view->hasImage();
    m_controls->setAvailable(image);
    m_controls->setZoom(m_view->zoom());
    // The position shows in the controls only when the info line, which has it, does not.
    m_controls->setPosition(m_playlist.index(), statusBar()->isVisible() ? 0 : m_playlist.count());

    const bool start = m_view->showsPlaceholder() && m_playlist.isEmpty() && m_directory.isEmpty();
    m_view->setPlaceholderHidden(start);
    if (start != m_start->isVisible())
        m_start->setVisible(start);

    QStringList facts;
    if (image && !m_shownPath.isEmpty()) {
        const QFileInfo info(m_shownPath);
        facts << info.fileName();
        const QSize size = m_view->imageSize();
        if (size.isValid())
            facts << QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
        if (info.size() > 0)
            facts << QLocale().formattedDataSize(info.size(), 1, QLocale::DataSizeTraditionalFormat);
    }
    m_fileInfo->setText(facts.join(QStringLiteral("  ·  ")));

    const QAction *loupe = findChild<QAction *>(QStringLiteral("loupe"));
    m_pixel->setVisible(m_metadataDock->isVisible() || (loupe && loupe->isChecked()));
}

void MainWindow::findCommand()
{
    // Each command with its menu, its key and whether it is on.
    QHash<QAction *, QString> menuOf;
    const auto top = menuBar()->actions();
    std::function<void(QMenu *, const QString &)> walk = [&](QMenu *menu, const QString &title) {
        const auto actions = menu->actions();
        for (QAction *action : actions) {
            if (action->menu())
                walk(action->menu(), title);
            else if (!menuOf.contains(action))
                menuOf.insert(action, title);
        }
    };
    for (QAction *action : top) {
        if (action->menu())
            walk(action->menu(), plainText(action));
    }
    QList<CommandPalette::Entry> entries;
    for (QAction *action : std::as_const(m_commands)) {
        if (!action->isEnabled() || action->objectName() == QLatin1String("commands"))
            continue;
        QString detail = menuOf.value(action);
        if (action->isCheckable())
            detail += action->isChecked() ? tr(" · on") : tr(" · off");
        entries.append({action->objectName(), plainText(action), detail,
                        action->shortcut().toString(QKeySequence::NativeText), [action] { action->trigger(); }});
    }
    const QStringList recent = QSettings().value("recent").toStringList();
    for (const QString &path : recent.mid(0, 8)) {
        const QFileInfo info(path);
        if (info.exists())
            entries.append({QString(), tr("Open %1").arg(info.fileName()), info.absolutePath(), QString(),
                            [this, path] { open({path}); }});
    }
    m_palette->open(entries, QSettings().value("ui/recentCommands").toStringList(), m_playlist.count(),
                    [this](int number) {
                        if (m_playlist.select(number - 1))
                            showCurrent();
                    });
}

void MainWindow::openShortcutSheet()
{
    QList<QMenu *> menus;
    const auto top = menuBar()->actions();
    for (QAction *action : top) {
        if (action->menu())
            menus << action->menu();
    }
    m_sheet->open(menus);
}

void MainWindow::focusPane(int step)
{
    // The panes in order, with the widget each gives the focus to.
    QList<std::pair<QWidget *, QWidget *>> panes{{m_view, m_view}};
    if (m_fileListDock && m_fileListDock->isVisible())
        panes.emplaceBack(m_fileListDock, m_fileList);
    if (m_metadataDock->isVisible())
        panes.emplaceBack(m_metadataDock, m_metadata);
    if (m_tabBar->isVisible())
        panes.emplaceBack(m_tabBar, m_tabBar);
    QWidget *focus = QApplication::focusWidget();
    int current = 0;
    for (int i = 0; i < panes.size(); ++i) {
        if (focus && (focus == panes[i].first || panes[i].first->isAncestorOf(focus)) && panes[i].first != m_view)
            current = i;
    }
    const int next = int((current + step + panes.size()) % panes.size());
    panes[next].second->setFocus(Qt::TabFocusReason);
    if (panes.size() > 1) {
        const QString name = panes[next].first == m_view ? tr("Image") : panes[next].first->windowTitle();
        m_toast->showMessage(name.isEmpty() ? tr("Tabs") : name);
    }
}

void MainWindow::escape()
{
    // The topmost thing first.
    if (m_palette && m_palette->isRevealed()) {
        m_palette->close();
        return;
    }
    if (m_sheet && m_sheet->isRevealed()) {
        m_sheet->close();
        return;
    }
    QWidget *focus = QApplication::focusWidget();
    if (focus && focus != this && focus != m_view && isAncestorOf(focus) && !m_view->isAncestorOf(focus)) {
        m_view->setFocus(Qt::OtherFocusReason); // from a panel back to the image
        return;
    }
    if (!m_view->selection().isEmpty()) {
        m_view->clearSelection();
        return;
    }
    if (m_view->property("slideshow").toBool())
        stopSlideshow();
    else if (isFullScreen())
        toggleFullScreen();
}
