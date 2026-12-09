// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// The interface around the image: floating controls, messages on the image, the start
// screen, the command palette, the shortcut sheet and moving between panes.

#include "mainwindow.h"
#include "xmp.h"
#include "settings.h"

#include <QPainter>

#include "ui/canvasmarks.h"
#include "ui/commandpalette.h"
#include "ui/controlbar.h"
#include "ui/overlay.h"
#include "ui/shortcutsheet.h"
#include "ui/startscreen.h"
#include "ui/theme.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QLocale>
#include <QPointer>
#include <QMenu>
#include <QMenuBar>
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
    auto lookup = [this](const QString &id) { return findAction(id); };

    m_toast = new Toast(m_view);
    m_busy = new BusyLine(m_view);
    m_dropZone = new DropZone(m_view);
    m_controls = new ControlBar(
        m_view, lookup, [this](double percent) { m_view->setZoomPercent(percent); },
        [this] { return menuBar()->actions(); });
    m_controls->setPinned(Settings::pinControls.value());
    m_start = new StartScreen(m_view, lookup, [this](const QString &path) { open({path}); });
    m_palette = new CommandPalette(centralWidget());
    m_sheet = new ShortcutSheet(centralWidget());
    connect(m_palette, &CommandPalette::ran, this, [](const QString &id) {
        QStringList recent = Settings::recentCommands.value();
        recent.removeAll(id);
        recent.prepend(id);
        Settings::recentCommands.set(recent.mid(0, 8));
    });

    // The info line: what is shown, quietly, under the image.
    m_fileInfo = new QLabel;
    m_fileInfo->setObjectName(QStringLiteral("fileInfo"));
    statusBar()->insertWidget(0, m_fileInfo);
    // The pixel under the pointer, beside the file's facts: a swatch and its values.
    // A click copies the color (again: the next format); right-click offers each format.
    statusBar()->removeWidget(m_pixel);
    m_pixelReadout = new QWidget;
    m_pixelReadout->setObjectName(QStringLiteral("pixelReadout"));
    auto *readout = new QHBoxLayout(m_pixelReadout);
    readout->setContentsMargins(14, 0, 0, 0);
    readout->setSpacing(6);
    m_swatch = new Swatch;
    m_swatch->setObjectName(QStringLiteral("swatch"));
    m_swatch->setFixedSize(12, 12);
    readout->addWidget(m_swatch);
    m_pixel->setParent(m_pixelReadout);
    m_pixel->show(); // removeWidget hid it
    m_pixel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // a narrow window cuts it, not grows
    m_pixel->setTextInteractionFlags(Qt::NoTextInteraction);
    readout->addWidget(m_pixel, 1);
    m_pixelReadout->setCursor(Qt::PointingHandCursor);
    m_pixelReadout->setToolTip(pixelReadoutTip());
    m_pixelReadout->setContextMenuPolicy(Qt::ActionsContextMenu);
    if (auto *formats = findChild<QMenu *>(QStringLiteral("colorMenu")))
        m_pixelReadout->addActions(formats->actions());
    m_pixelReadout->installEventFilter(this);
    m_pixelReadout->hide();
    statusBar()->insertWidget(1, m_pixelReadout, 1);
    statusBar()->setSizeGripEnabled(false);
    for (QLabel *label : {m_status, m_pixel})
        label->setFont(Theme::tabular(label->font()));
    // Clear of the window's rounded corners (large on macOS), labels and messages alike.
#ifdef Q_OS_MACOS
    constexpr int kInset = 16;
#else
    constexpr int kInset = 8;
#endif
    statusBar()->setContentsMargins(kInset, 0, kInset, 0);
    statusBar()->setStyleSheet(QStringLiteral("QStatusBar::item { border: none; }"));
    statusBar()->setVisible(Settings::infoLine.value());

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
        if (QAction *action = findAction(QString::fromLatin1(id))) {
            connect(action, &QAction::triggered, this, [this] {
                QTimer::singleShot(160, this, [this] {
                    if (m_view->hasImage() && !m_controls->isRevealed())
                        m_toast->showMessage(tr("Zoom %1%").arg(qRound(m_view->zoom() * 100)));
                });
            });
        }
    }
    // The pixel readout belongs to close inspection: the Information panel or the loupe.
    connect(m_metadataDock, &QDockWidget::visibilityChanged, this, [this] {
        loadInformation();
        updateChrome();
    });
    if (QAction *loupe = action(QStringLiteral("loupe")))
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
          "saveCopy", "saveSelection", "print", "reload", "", "rename", "copyTo", "moveTo", "newFolder", "trash", "delete", "",
          "reveal", "openExternal", "externalEditor", "openMap", "", "closeImage", "closeTab", "closeWindow",
          "", "quit"}},
        {tr("&Edit"),
         {"undoFile", "", "copyImage", "copyFile", "copyPath", "copyName", "copyColor", "@colorMenu", "paste", "",
          "selectAll", "invertSelection", "", "@ratingMenu", "", "preferences", "importSettings", "exportSettings"}},
        {tr("&View"),
         {"fit", "fitWidth", "fitHeight", "actualSize", "zoomIn", "zoomOut", "zoomTo", "integerZoom",
          "lockView", "@panMenu", "", "information", "histogram", "fileList", "fileListGrid", "", "fullScreen", "slideshow",
          "", "pinControls", "infoLine", "", "@colorVisionMenu"}},
        {tr("&Image"),
         {"rotateRight", "rotateLeft", "rotateHalf", "tilt", "flipH", "flipV", "resetTransform",
          "showOriginal", "", "rotateFileRight", "rotateFileLeft", "", "loupe", "clipping", "@guidesMenu", "clearSelection", "colorManagement", "",
          "@animationMenu"}},
        {tr("&Go"),
         {"previous", "next", "first", "last", "random", "jump", "parent", "", "nextTab", "previousTab", "",
          "@favoritesMenu", "", "@sortMenu", "recursive", "hiddenFiles", "wrap", "shuffle", "", "filter",
          "advancedFilter", "clearFilters"}},
        {tr("&Tools"),
         {"compare", "compareEdited", "overlay", "toggleLast", "", "duplicates", "similar", "", "@batchMenu",
          "shareResized", "trashRejected", "exportList", "", "formats"}},
        {tr("&Window"), {"borderless", "onTop", "", "nextPane", "previousPane"}},
        {tr("&Help"), {"commands", "shortcuts", "", "commandLineTool", "checkForUpdates", "about"}},
    };

    // The menus of before stay as owners of their actions; they leave the menu bar.
    // Actions with a menu role leave them too: macOS puts such an action in the
    // application menu once for every menu that holds it.
    for (QAction *top : menuBar()->actions()) {
        if (QMenu *old = top->menu()) {
            for (QAction *action : old->actions()) {
                if (action->menuRole() != QAction::NoRole && action->menuRole() != QAction::TextHeuristicRole)
                    old->removeAction(action);
            }
        }
    }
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
                entry = findAction(item);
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
        if (QAction *action = findAction(command))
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

Swatch::Swatch(QWidget *parent)
    : QWidget(parent)
{
}

void Swatch::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    update();
}

void Swatch::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(128, 128, 128, 150), 1));
    painter.setBrush(m_color);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
}

void MainWindow::holdStartScreen(std::chrono::milliseconds time)
{
    m_startHeld = true;
    updateChrome();
    QTimer::singleShot(time, this, [this] {
        m_startHeld = false;
        updateChrome();
    });
}

void MainWindow::updateChrome()
{
    if (!m_controls)
        return;
    const bool image = m_view->hasImage();
    m_controls->setAvailable(image);
    m_controls->setZoom(m_view->zoom());
    const bool start = m_view->showsPlaceholder() && m_playlist.isEmpty() && m_directory.isEmpty() && !m_startHeld;
    m_view->setPlaceholderHidden(start || m_startHeld);
    if (start != m_start->isVisible())
        m_start->setVisible(start);
    // The info line, unless it is turned off, in full screen, or has nothing to say yet.
    const bool info = !isFullScreen() && !start && Settings::infoLine.value();
    if (info != statusBar()->isVisibleTo(this))
        statusBar()->setVisible(info);
    // The position shows in the controls only when the info line, which has it, does not.
    m_controls->setPosition(m_playlist.index(), info ? 0 : m_playlist.count());

    QStringList facts;
    if (image && !m_shownPath.isEmpty()) {
        const QFileInfo info(m_shownPath);
        if (Settings::infoName.value())
            facts << info.fileName();
        const QSize size = m_view->imageSize();
        if (size.isValid() && Settings::infoDimensions.value())
            facts << QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
        // The size is read once per file, on a thread of its own, not at every update.
        if (m_sizePath != m_shownPath) {
            m_sizePath = m_shownPath;
            m_shownFileSize = 0;
            const QString path = m_shownPath;
            // The window may be gone when the thread is done: it is reached only through a guard.
            const QPointer<MainWindow> self(this);
            QThreadPool::globalInstance()->start([self, path] {
                const qint64 size = QFileInfo(path).size();
                if (!self)
                    return;
                QMetaObject::invokeMethod(self.data(), [self, path, size] {
                    if (!self || path != self->m_sizePath)
                        return;
                    self->m_shownFileSize = size;
                    self->updateChrome();
                }, Qt::QueuedConnection);
            });
        }
        if (Settings::infoFileSize.value() && m_shownFileSize > 0)
            facts << QLocale().formattedDataSize(m_shownFileSize, 1, QLocale::DataSizeTraditionalFormat);
    }
    if (!m_shownPath.isEmpty() && m_shownRating != 0)
        facts << Xmp::describe(m_shownRating);
    m_fileInfo->setText(facts.join(QStringLiteral("  ·  ")));

    m_pixelReadout->setVisible(image && m_pixelColor.isValid() && Settings::infoPixel.value());
}

namespace {
// A color as CSS writes it, which design tools and code accept as pasted.
QString colorText(const QColor &color, int format)
{
    const bool opaque = color.alpha() == 255;
    const QString alpha = QString::number(color.alphaF(), 'g', 2);
    switch (format) {
    case 1:
        return opaque ? QStringLiteral("rgb(%1, %2, %3)").arg(color.red()).arg(color.green()).arg(color.blue())
                      : QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    case 2: {
        const int h = qMax(0, color.hslHue()), s = qRound(color.hslSaturationF() * 100),
                  l = qRound(color.lightnessF() * 100);
        return opaque ? QStringLiteral("hsl(%1, %2%, %3%)").arg(h).arg(s).arg(l)
                      : QStringLiteral("hsla(%1, %2%, %3%, %4)").arg(h).arg(s).arg(l).arg(alpha);
    }
    default:
        return opaque ? color.name() : color.name() + QStringLiteral("%1").arg(color.alpha(), 2, 16, QLatin1Char('0'));
    }
}
constexpr int kColorFormats = 3; // hex, rgb, hsl: what C goes through
const char *const kFormatNames[] = {QT_TRANSLATE_NOOP("MainWindow", "Hex"), QT_TRANSLATE_NOOP("MainWindow", "RGB"),
                                    QT_TRANSLATE_NOOP("MainWindow", "HSL")};
} // namespace

QString MainWindow::pixelReadoutTip() const
{
    return tr("Click to copy the color; click again for the next format.\n"
              "%1 copies the color under the pointer the same way.")
        .arg(action(QStringLiteral("copyColor"))->shortcut().toString(QKeySequence::NativeText));
}

void MainWindow::showPixel(const QPoint &at, const QColor &color, const QString &name)
{
    if (at != m_pixelAt || color != m_pixelColor)
        m_pixelCopiedAt = 0; // another pixel: C starts again at hex
    m_pixelAt = at;
    m_pixelColor = color;
    m_pixelPath = m_shownPath;
    if (!color.isValid()) {
        m_pixel->clear();
        m_pixelReadout->hide();
        return;
    }
    m_pixel->setText(QStringLiteral("x %1, y %2   %3   %4   %5   ≈ %6")
                         .arg(at.x()).arg(at.y())
                         .arg(colorText(color, 0), colorText(color, 1), colorText(color, 2), name));
    m_swatch->setColor(color); // painted, not styled: this runs on every mouse move
    m_pixelReadout->setVisible(m_view->hasImage() && Settings::infoPixel.value());
}

void MainWindow::copyPixel(int format)
{
    if (!m_pixelColor.isValid()) {
        notify(tr("Point at the image to pick a color"));
        return;
    }
    // A reduced image blends neighboring pixels: read the file's own pixel first.
    if (m_view->path() == m_pixelPath && m_view->image().size() != m_view->imageSize()
        && !m_view->image().isNull()) {
        const QPoint at = m_pixelAt;
        const QString path = m_pixelPath;
        withFullImage([this, format, at, path](const QImage &) {
            if (m_view->path() != path)
                return;
            const QImage &image = m_view->image();
            // A decoder whose picture differs from the size it announced: the color
            // under the pointer is the best there is.
            if (image.size() == m_view->imageSize() && image.rect().contains(at))
                showPixel(at, image.pixelColor(at));
            copyColorText(format);
        });
        return;
    }
    copyColorText(format);
}

void MainWindow::copyColorText(int format)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool cycling = format < 0;
    if (cycling)
        format = m_pixelCopiedAt > 0 && now - m_pixelCopiedAt < 3000 ? (m_pixelFormat + 1) % kColorFormats : 0;
    const QString text = format == 3 ? QStringLiteral("%1, %2").arg(m_pixelAt.x()).arg(m_pixelAt.y())
                                     : colorText(m_pixelColor, format);
    QApplication::clipboard()->setText(text);
    m_pixelFormat = format;
    m_pixelCopiedAt = cycling ? now : 0;
    // The color in words too, for anyone who cannot tell it by looking.
    const QString said = format == 3 || m_pixelColor.alpha() == 0
                             ? text
                             : tr("%1 (%2)").arg(text, ColorVision::colorName(m_pixelColor));
    if (cycling) {
        const QString again = action(QStringLiteral("copyColor"))->shortcut().toString(QKeySequence::NativeText);
        notify(tr("Copied %1  ·  %2 again for %3").arg(said, again, QCoreApplication::translate("MainWindow", kFormatNames[(format + 1) % kColorFormats])));
    } else {
        notify(tr("Copied %1").arg(said));
    }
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
    const QStringList recent = Settings::recent.value();
    for (const QString &path : recent.mid(0, 8)) {
        // Whether the file is still there is checked when it is chosen: asking now could wait on a
        // network drive that is gone.
        const QFileInfo info(path);
        entries.append({QString(), tr("Open %1").arg(info.fileName()), info.absolutePath(), QString(),
                        [this, path] {
                            if (QFileInfo::exists(path))
                                open({path});
                            else
                                notify(tr("%1 is no longer there.").arg(QDir::toNativeSeparators(path)), 4000);
                        }});
    }
    m_palette->open(entries, Settings::recentCommands.value(), m_playlist.count(),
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
    if (m_inSlideshow)
        stopSlideshow();
    else if (isFullScreen())
        toggleFullScreen();
}
