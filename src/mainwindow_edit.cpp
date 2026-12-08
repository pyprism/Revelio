// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Changes to the files themselves that keep the picture as it is: star ratings and
// rejects for sorting out a shoot, and turning a JPEG file without saving it again.
// Also saving the part of a picture chosen with Shift + drag.

#include "mainwindow.h"

#include "filefacts.h"
#include "fileops.h"
#include "ratings.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>

#include <algorithm>

void MainWindow::createEditExtras(QMenu *file, QMenu *edit, QMenu *view, QMenu *tools)
{
    using K = QKeySequence;
    // The keys of Adobe Bridge: Ctrl+0 to Ctrl+5, and Alt+Delete to reject. On a Mac the
    // key marked "delete" is Backspace, so both are bound.
    auto *ratings = new QMenu(tr("&Rating"), this);
    ratings->setObjectName(QStringLiteral("ratingMenu"));
    edit->addMenu(ratings);
    command(ratings, "rate0", tr("&Clear Rating"), {K(Qt::CTRL | Qt::Key_0)}, [this] { rate(0); });
    const Qt::Key digits[] = {Qt::Key_0, Qt::Key_1, Qt::Key_2, Qt::Key_3, Qt::Key_4, Qt::Key_5};
    for (int stars = 1; stars <= 5; ++stars) {
        command(ratings, QStringLiteral("rate%1").arg(stars), tr("Rate &%n Star(s)", nullptr, stars),
                {K(Qt::CTRL | digits[stars])}, [this, stars] { rate(stars); });
    }
    command(ratings, "reject", tr("&Reject"), {K(Qt::ALT | Qt::Key_Delete), K(Qt::ALT | Qt::Key_Backspace)},
            [this] { rate(Ratings::kRejected); });
    for (QAction *action : ratings->actions())
        action->setToolTip(tr("Kept as XMP, as other photo programs keep it: in a JPEG file itself, "
                              "beside any other file in an .xmp file."));

    command(file, "saveSelection", tr("Save Se&lection As…"), {}, [this] { saveSelection(); });

    // Lightroom's keys for turning a photo.
    QAction *right = command(view, "rotateFileRight", tr("Rotate &File Clockwise"),
                             {K(Qt::CTRL | Qt::Key_BracketRight)}, [this] { rotateFiles(1); });
    QAction *left = command(view, "rotateFileLeft", tr("Rotate File Co&unterclockwise"),
                            {K(Qt::CTRL | Qt::Key_BracketLeft)}, [this] { rotateFiles(-1); });
    for (QAction *turn : {right, left})
        turn->setToolTip(tr("Turns a JPEG file by changing its orientation tag. The picture is not saved "
                            "again, so nothing is lost."));

    command(tools, "trashRejected", tr("Move Re&jected Files to Trash…"), {}, [this] { trashRejected(); });
}

QStringList MainWindow::shownOrSelected() const
{
    if (m_shownPath.isEmpty())
        return {};
    const QStringList selected = selectedPaths();
    return selected.size() > 1 && selected.contains(m_shownPath) ? selected : QStringList{m_shownPath};
}

void MainWindow::rate(int stars)
{
    // Unlike moving or deleting, this does not wait for a fade to end: the title and the
    // info line already name the new file, a key pressed straight after a step is meant
    // for it, and a rating can be undone. It does wait for files being moved or renamed.
    if (m_fileBusy) {
        notify(tr("Wait for the file operation to finish"), 1500);
        return;
    }
    const QStringList paths = shownOrSelected();
    if (paths.isEmpty())
        return;
    // Shown at once, written in order on a thread of its own: keys can follow each other
    // as fast as the photos do.
    if (paths.contains(m_shownPath)) {
        m_shownRating = stars;
        updateChrome();
    }
    const QString what = stars == Ratings::kRejected ? tr("Rejected")
                         : stars == 0               ? tr("Rating cleared")
                                                    : Xmp::describe(stars);
    notify(paths.size() == 1 ? what : tr("%1: %n file(s)", nullptr, int(paths.size())).arg(what), 1500);

    const QPointer<MainWindow> self(this);
    const QString group = QStringLiteral("rating\n") + paths.join(QLatin1Char('\n'));
    Ratings::queue([self, paths, stars, group] {
        QList<QPair<QString, int>> before; // the ratings this changed, for undo
        QStringList errors;
        for (const QString &path : paths) {
            const int was = Ratings::read(path);
            const QString error = Ratings::write(path, stars);
            if (error.isEmpty())
                before.append({path, was});
            else
                errors << error;
        }
        QMetaObject::invokeMethod(qApp, [self, before, errors, group] {
            if (!self)
                return;
            if (!errors.isEmpty()) {
                QString text = errors.first();
                if (errors.size() > 1)
                    text += QStringLiteral("\n\n") + tr("%n more file(s) could not be rated.", nullptr, int(errors.size() - 1));
                self->readShownRating(); // what the file really holds
                QMessageBox::warning(self, tr("Rating"), text);
            }
            if (!before.isEmpty()) {
                self->pushUndo(tr("Rating"), [before] {
                    QString failure;
                    for (const auto &[path, was] : before) {
                        const QString error = Ratings::write(path, was);
                        if (!error.isEmpty() && failure.isEmpty())
                            failure = error;
                    }
                    return failure;
                }, group);
            }
            // A filter by rating shows the change: a file that no longer matches leaves.
            if (self->m_imageFilter.rating != ImageFilter::Rating::Any)
                self->m_rescanTimer.start();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::readShownRating()
{
    const QString path = m_shownPath;
    m_shownRating = path.isEmpty() ? 0 : Ratings::known(path).value_or(0);
    if (path.isEmpty())
        return;
    // After any write still queued for it, so what is read is what was asked for.
    const QPointer<MainWindow> self(this);
    Ratings::queue([self, path] {
        const int stars = Ratings::read(path);
        QMetaObject::invokeMethod(qApp, [self, path, stars] {
            if (!self || self->m_shownPath != path || self->m_shownRating == stars)
                return;
            self->m_shownRating = stars;
            self->updateChrome();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::rotateFiles(int turns)
{
    if (!canActOnShownFile() || m_fileBusy)
        return;
    const QStringList paths = shownOrSelected();
    if (paths.isEmpty())
        return;
    QStringList jpegs;
    for (const QString &path : paths) {
        if (Ratings::embeds(path))
            jpegs << path;
    }
    if (jpegs.isEmpty()) {
        notify(tr("Only JPEG files can be turned without saving them again. Turn the view (%1) "
                  "and use Save a Copy instead.").arg(keyOf(QStringLiteral("rotateRight"))), 5000);
        return;
    }
    const int skipped = int(paths.size() - jpegs.size());
    const auto resume = holdStill();
    auto turned = std::make_shared<QStringList>();
    auto errors = std::make_shared<QStringList>();
    runFileOperation(
        [jpegs, turns, turned, errors] {
            for (const QString &path : jpegs) {
                const QString error = FileOps::rotate(path, turns);
                if (error.isEmpty())
                    turned->append(path);
                else
                    errors->append(error);
            }
            return errors->isEmpty() ? QString() : errors->first();
        },
        [this, turns, turned, errors, skipped, resume](const QString &error) {
            if (!error.isEmpty()) {
                QString text = error;
                if (errors->size() > 1)
                    text += QStringLiteral("\n\n") + tr("%n more file(s) were left as they are.", nullptr, int(errors->size() - 1));
                QMessageBox::warning(this, tr("Rotate File"), text);
            }
            if (!turned->isEmpty()) {
                const QStringList done = *turned;
                const QPointer<MainWindow> self(this);
                pushUndo(tr("Rotate File"), [self, done, turns] {
                    QString failure;
                    for (const QString &path : done) {
                        const QString problem = FileOps::rotate(path, -turns);
                        if (!problem.isEmpty() && failure.isEmpty())
                            failure = problem;
                    }
                    QMetaObject::invokeMethod(qApp, [self, done] {
                        if (!self)
                            return;
                        for (const QString &path : done)
                            self->m_thumbs.remove(path);
                    }, Qt::QueuedConnection);
                    return failure;
                });
                filesEdited(done);
            }
            if (skipped > 0)
                notify(tr("%n file(s) left as they are: only JPEG files can be turned this way.", nullptr, skipped), 4000);
            else if (!turned->isEmpty())
                notify(turns > 0 ? tr("File turned clockwise") : tr("File turned counterclockwise"), 1500);
            resume();
        });
}

void MainWindow::filesEdited(const QStringList &paths)
{
    for (const QString &path : paths) {
        m_thumbs.remove(path);
        FileFacts::forget(path);
    }
    m_pipeline.clearCache();
    if (paths.contains(m_shownPath))
        showCurrent();
    else
        updateStatus();
}

void MainWindow::trashRejected()
{
    if (m_fileBusy || (m_directory.isEmpty() && m_playlist.allFiles().isEmpty()))
        return;
    // Every file here, also those a filter hides: "not rejected" is how rejects are kept
    // out of sight while sorting, and they are the ones meant.
    const QString directory = m_directory;
    const ScanOptions options = m_options;
    const QStringList listed = m_playlist.allFiles();
    auto rejected = std::make_shared<QStringList>();
    runFileOperation(
        [directory, options, listed, rejected] {
            const QStringList files = directory.isEmpty() ? listed : Playlist::scanDirectory(directory, options);
            for (const QString &path : files) {
                if (Ratings::read(path) == Ratings::kRejected)
                    rejected->append(path);
            }
            return QString();
        },
        [this, rejected](const QString &) {
            if (rejected->isEmpty()) {
                notify(tr("No file here is rejected. Reject a picture with %1.").arg(keyOf(QStringLiteral("reject"))),
                       4000);
                return;
            }
            const QStringList shown = m_playlist.files();
            const int hidden = int(std::count_if(rejected->cbegin(), rejected->cend(),
                                                 [&shown](const QString &path) { return !shown.contains(path); }));
            QString question = tr("Move the %n rejected file(s) to the trash?", nullptr, int(rejected->size()));
            if (hidden > 0)
                question += QStringLiteral("\n\n") + tr("%n of them are not shown now, because of the filter.", nullptr, hidden);
            batchDelete(*rejected, question);
        });
}

void MainWindow::saveSelection()
{
    const QRect region = m_view->selection();
    if (region.isEmpty()) {
        notify(tr("First choose a part of the picture: Shift + drag on it."), 3000);
        return;
    }
    saveCopy(region);
}
