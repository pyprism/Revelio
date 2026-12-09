// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Viewing aids: tilt, guides, loupe, clipping, selection, animation frames.

#include "mainwindow.h"
#include "settings.h"

#include "contactsheet.h"
#include "dialogs.h"
#include "progress.h"

#include <QAction>
#include <QActionGroup>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>

#include <memory>

void MainWindow::createViewExtras(QMenu *view, QMenu *animation)
{
    using K = QKeySequence;

    // Animation: frames
    command(animation, "previousFrame", tr("Pre&vious Frame"), {K(Qt::Key_Comma)},
            [this] { m_view->previousFrame(); });
    command(animation, "firstFrame", tr("First Frame"), {K(Qt::ALT | Qt::Key_Home)},
            [this] { m_view->firstFrame(); });
    command(animation, "lastFrame", tr("Last Frame"), {K(Qt::ALT | Qt::Key_End)},
            [this] { m_view->lastFrame(); });
    auto *loopMenu = animation->addMenu(tr("&Loop Mode"));
    auto *loops = new QActionGroup(this);
    const std::pair<QString, Animator::Loop> modes[] = {
        {tr("Repeat Forever"), Animator::Loop::Forever},
        {tr("Play Once, Return to First Frame"), Animator::Loop::Once},
        {tr("Play Once, Stay on Last Frame"), Animator::Loop::StopAtEnd}};
    const int savedLoop = Settings::animationLoop.value();
    for (int i = 0; i < 3; ++i) {
        QAction *action = loopMenu->addAction(modes[i].first);
        action->setObjectName(QStringLiteral("loop%1").arg(i));
        action->setCheckable(true);
        action->setChecked(i == savedLoop);
        loops->addAction(action);
        connect(action, &QAction::triggered, this, [this, i, loop = modes[i].second] {
            Settings::animationLoop.set(i);
            m_view->setLoopMode(loop);
        });
    }
    m_view->setLoopMode(modes[qBound(0, savedLoop, 2)].second);
    command(animation, "saveFrames", tr("&Save All Frames…"), {}, [this] { saveAllFrames(); });
    command(animation, "frameSheet", tr("Frame &Contact Sheet…"), {},
            [this] { frameContactSheet(); });

    // View aids
    auto *aids = view->addMenu(tr("&Aids"));
    command(aids, "tilt", tr("Rotate by &Angle…"), {K(Qt::SHIFT | Qt::Key_A)}, [this] {
        if (!m_view->hasImage())
            return;
        bool ok = false;
        const double angle = QInputDialog::getDouble(this, tr("Rotate by Angle"),
                                                     tr("Degrees (positive turns clockwise):"),
                                                     m_view->tilt(), -45.0, 45.0, 1, &ok);
        if (ok)
            m_view->setTilt(angle);
    });
    auto checkable = [&](const QString &id, const QString &text, const K &key,
                         std::function<void(bool)> changed) {
        QAction *action = command(aids, id, text, key.isEmpty() ? QList<K>{} : QList<K>{key});
        action->setCheckable(true);
        connect(action, &QAction::toggled, this, changed);
        return action;
    };
    checkable("showOriginal", tr("Show &Original (without rotation or flips)"),
              K(Qt::Key_Backslash), [this](bool on) { m_view->setShowOriginal(on); });
    checkable("loupe", tr("&Loupe"), K(Qt::SHIFT | Qt::Key_Z),
              [this](bool on) { m_view->setLoupe(on); });
    checkable("clipping", tr("Highlight &Clipped Shadows and Highlights"),
              K(Qt::SHIFT | Qt::Key_C), [this](bool on) { m_view->setClipping(on); });
    auto *guideMenu = aids->addMenu(tr("&Guides"));
    guideMenu->setObjectName(QStringLiteral("guidesMenu"));
    auto *guides = new QActionGroup(this);
    const std::pair<QString, ImageView::Guides> kinds[] = {
        {tr("None"), ImageView::Guides::None},
        {tr("Rule of Thirds"), ImageView::Guides::Thirds},
        {tr("Grid"), ImageView::Guides::Grid}};
    for (const auto &[name, kind] : kinds) {
        QAction *action = guideMenu->addAction(name);
        action->setObjectName(QStringLiteral("guides%1").arg(int(kind)));
        action->setCheckable(true);
        action->setChecked(kind == ImageView::Guides::None);
        guides->addAction(action);
        connect(action, &QAction::triggered, this, [this, kind = kind] { m_view->setGuides(kind); });
    }
    command(aids, "clearSelection", tr("Clear Se&lection"), {},
            [this] { m_view->clearSelection(); });
    auto *managed = command(aids, "colorManagement", tr("Apply Embedded Color &Profiles"), {});
    managed->setCheckable(true);
    managed->setChecked(Settings::colorManaged.value());
    connect(managed, &QAction::toggled, this, [this](bool on) {
        Settings::colorManaged.set(on);
        ImageLoader::setColorManagement(on);
        m_pipeline.clearCache();
        if (!m_shownPath.isEmpty())
            showCurrent();
    });
    view->addSeparator();
}

namespace {
// A picture for the overlay: oriented, in sRGB, no larger than needed.
QImage overlayImage(const QString &path)
{
    return ImageLoader::decode(path, QSize(2400, 2400), 0, false).image;
}
}

void MainWindow::compareOverlay()
{
    if (m_shownPath.isEmpty())
        return;
    const QString first = m_shownPath;
    const QString second = QFileDialog::getOpenFileName(this, tr("Overlay With"),
                                                        QFileInfo(first).absolutePath());
    if (second.isEmpty())
        return;
    notify(tr("Reading images…"), 15000); // until the result replaces it
    m_decodePool.start([this, first, second] {
        const QImage a = overlayImage(first), b = overlayImage(second);
        QMetaObject::invokeMethod(this, [this, a, b, first, second] {
            clearNotice();
            if (a.isNull() || b.isNull()) {
                QMessageBox::warning(this, tr("Overlay"), tr("One of the images could not be read."));
                return;
            }
            auto *dialog = new OverlayDialog(a, QFileInfo(first).fileName(), b,
                                             QFileInfo(second).fileName(), this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
        }, Qt::QueuedConnection);
    });
}

// The file as stored against what is shown now, with rotation and flips applied.
void MainWindow::compareEdited()
{
    if (!canActOnShownImage())
        return;
    if (!m_view->isTransformed()) {
        notify(tr("Rotate or flip the image first."), 4000);
        return;
    }
    const QString path = m_shownPath;
    withFullImage([this, path](const QImage &edited) {
        m_decodePool.start([this, path, shown = edited] {
            const QImage original = overlayImage(path);
            // The same size as the original: the overlay does not need more than a screen's worth.
            const QImage edited = qMax(shown.width(), shown.height()) > 2400
                                      ? shown.scaled(2400, 2400, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                      : shown;
            QMetaObject::invokeMethod(this, [this, path, original, edited] {
                if (original.isNull())
                    return;
                auto *dialog = new OverlayDialog(original, tr("Original"), edited, tr("Edited view"), this);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->show();
            }, Qt::QueuedConnection);
        });
    });
}

void MainWindow::toggleLastImage()
{
    if (m_previousPath.isEmpty() || !m_playlist.select(m_previousPath))
        return;
    m_stepDirection = 0;
    showCurrent();
}

namespace {
// Hands out the frames of one file in order, to successive steps of one job.
struct FrameSource
{
    explicit FrameSource(const QString &path) : reader(path) {}
    QImageReader reader;
};
}

void MainWindow::saveAllFrames()
{
    if (!m_view->isAnimated() || m_view->path().isEmpty()) {
        QMessageBox::information(this, tr("Save All Frames"), tr("This image has no frames."));
        return;
    }
    const QString source = m_view->path();
    // Counted by the animation as it plays: counting here would read the whole file on this thread.
    const int frames = m_view->frameCount();
    if (frames <= 0) {
        QMessageBox::information(this, tr("Save All Frames"),
                                 tr("The number of frames is not known yet. Try again in a moment."));
        return;
    }
    const QString folder = QFileDialog::getExistingDirectory(
        this, tr("Save All Frames To"), QFileInfo(source).absolutePath());
    if (folder.isEmpty())
        return;
    const QString base = QFileInfo(source).completeBaseName();
    int existing = 0;
    for (int index = 0; index < frames && existing == 0; ++index)
        existing += QFileInfo::exists(QDir(folder).filePath(
            QStringLiteral("%1-%2.png").arg(base).arg(index + 1, 4, 10, QLatin1Char('0')))) ? 1 : 0;
    if (existing > 0
        && QMessageBox::question(this, tr("Save All Frames"),
                                 tr("Files of these names are already in the folder. Replace them?"),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
               != QMessageBox::Yes)
        return;
    auto frameSource = std::make_shared<FrameSource>(source);
    const auto hold = holdStill();
    runWithProgress(
        this, &m_toolPool, tr("Saving frames…"), frames,
        [frameSource, folder, base](int index) -> QString {
            QImage image;
            if (!frameSource->reader.read(&image))
                return QObject::tr("Frame %1 could not be read.").arg(index + 1);
            const QString target = QDir(folder).filePath(
                QStringLiteral("%1-%2.png").arg(base).arg(index + 1, 4, 10, QLatin1Char('0')));
            return image.save(target) ? QString()
                                      : QObject::tr("%1 could not be written.").arg(target);
        },
        [this, hold, frames](int completed, const QStringList &errors, bool cancelled) {
            hold();
            if (!errors.isEmpty())
                QMessageBox::warning(this, tr("Save All Frames"), errors.first());
            else if (cancelled)
                QMessageBox::information(this, tr("Save All Frames"),
                                         tr("Stopped after %1 of %2 frames.").arg(completed).arg(frames));
        },
        &m_cancelTools);
}

void MainWindow::frameContactSheet()
{
    if (!m_view->isAnimated() || m_view->path().isEmpty()) {
        QMessageBox::information(this, tr("Frame Contact Sheet"), tr("This image has no frames."));
        return;
    }
    const QString source = m_view->path();
    int frames = m_view->frameCount();
    if (frames <= 0)
        frames = QImageReader(source).imageCount();
    if (frames <= 0) {
        QMessageBox::information(this, tr("Frame Contact Sheet"),
                                 tr("The number of frames is not known yet. Try again in a moment."));
        return;
    }
    constexpr int kMaxFrames = 100;
    constexpr int kCell = 160;
    // Only every n-th frame when there are very many.
    const int stride = (frames + kMaxFrames - 1) / kMaxFrames;
    auto frameSource = std::make_shared<FrameSource>(source);
    auto collected = std::make_shared<QList<QImage>>();
    auto captions = std::make_shared<QStringList>();
    const auto hold = holdStill();
    runWithProgress(
        this, &m_toolPool, tr("Reading frames…"), frames,
        [frameSource, collected, captions, stride](int index) -> QString {
            QImage image;
            if (!frameSource->reader.read(&image))
                return QObject::tr("Frame %1 could not be read.").arg(index + 1);
            if (index % stride == 0) {
                // Keep only a small copy, so a long animation stays light.
                collected->append(image.scaled(kCell, kCell, Qt::KeepAspectRatio,
                                               Qt::SmoothTransformation));
                captions->append(QString::number(index + 1));
            }
            return {};
        },
        [this, hold, collected, captions](int, const QStringList &errors, bool) {
            hold();
            if (collected->isEmpty()) {
                QMessageBox::warning(this, tr("Frame Contact Sheet"),
                                     errors.isEmpty() ? tr("No frame could be read.") : errors.first());
                return;
            }
            const QImage sheet = buildContactSheet(*collected, *captions, 0, kCell);
            PreviewDialog dialog(tr("Frame Contact Sheet"), sheet, this);
            dialog.exec();
        },
        &m_cancelTools);
}
