// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Several files at once, undo, and sharing helpers.

#include "mainwindow.h"
#include "ratings.h"
#include "settings.h"

#include "batch.h"
#include "contactsheet.h"
#include "extraformats.h"
#include "fileops.h"
#include "metadata.h"
#include "progress.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QStatusBar>
#include <QUrl>

#include <memory>

void MainWindow::createBatchExtras(QMenu *file, QMenu *edit, QMenu *tools)
{
    using K = QKeySequence;
    Q_UNUSED(file)

    edit->addSeparator();
    m_undoAction = command(edit, "undoFile", tr("&Undo File Operation"), {K(Qt::CTRL | Qt::Key_Z)},
                           [this] { undoFileOperation(); });
    m_undoAction->setEnabled(false);
    command(edit, "selectAll", tr("Select &All Files"), {K(Qt::CTRL | Qt::Key_A)}, [this] {
        m_fileListDock->show();
        refreshFileList();
        m_fileList->selectAll();
    });
    command(edit, "invertSelection", tr("&Invert Selection"), {}, [this] {
        m_fileListDock->show();
        refreshFileList();
        for (int i = 0; i < m_fileList->count(); ++i)
            m_fileList->item(i)->setSelected(!m_fileList->item(i)->isSelected());
    });

    auto *batch = tools->addMenu(tr("&Selected Files"));
    batch->setObjectName(QStringLiteral("batchMenu"));
    batch->setToolTipsVisible(true);
    command(batch, "batchRename", tr("&Rename…"), {}, [this] { batchRename(); });
    command(batch, "batchCopy", tr("&Copy To…"), {}, [this] { batchCopyMove(false); });
    command(batch, "batchMove", tr("&Move To…"), {}, [this] { batchCopyMove(true); });
    command(batch, "batchDelete", tr("Move to &Trash"), {}, [this] { batchDelete(); });
    batch->addSeparator();
    command(batch, "batchConvert", tr("Con&vert, Resize or Rotate Copies…"), {},
            [this] { batchConvert(); });
    command(batch, "contactSheet", tr("Contact &Sheet…"), {}, [this] { contactSheetOfSelection(); });
    command(tools, "overlay", tr("&Overlay With…"), {}, [this] { compareOverlay(); });
    command(tools, "compareEdited", tr("Compare &Original and Edited View"), {},
            [this] { compareEdited(); });
    command(tools, "toggleLast", tr("&Toggle With Previous Image"), {K(Qt::Key_T)},
            [this] { toggleLastImage(); });
    command(tools, "shareResized", tr("Resize for S&haring…"), {}, [this] { shareResized(); });
}

// ---------------------------------------------------------------- undo

void MainWindow::pushUndo(const QString &text, std::function<QString()> undo, const QString &group)
{
    if (!group.isEmpty() && !m_undo.isEmpty() && m_undo.last().group == group)
        return; // undoing the first of the run restores what was there before all of it
    m_undo.append({text, std::move(undo), group});
    // Ratings come by the dozen while sorting: the oldest of them goes first, so that a
    // move to the trash can still be undone after rating twenty pictures.
    while (m_undo.size() > 20) {
        const auto rating = std::find_if(m_undo.begin(), m_undo.end() - 1,
                                         [](const UndoStep &step) { return step.group.startsWith(QLatin1String("rating\n")); });
        m_undo.erase(rating != m_undo.end() - 1 ? rating : m_undo.begin());
    }
    m_undoAction->setEnabled(true);
    m_undoAction->setText(tr("&Undo %1").arg(text));
}

void MainWindow::undoFileOperation()
{
    if (m_undo.isEmpty() || m_fileBusy)
        return;
    const UndoStep step = m_undo.takeLast();
    m_undoAction->setEnabled(!m_undo.isEmpty());
    m_undoAction->setText(m_undo.isEmpty() ? tr("&Undo File Operation")
                                           : tr("&Undo %1").arg(m_undo.last().text));
    m_view->releaseFile();
    runFileOperation(step.undo, [this, step](const QString &error) {
        if (!error.isEmpty())
            QMessageBox::warning(this, tr("Undo"), error);
        else
            notify(tr("Undone: %1").arg(step.text), 4000);
        m_pipeline.clearCache();
        readShownRating(); // an undone rating changes no picture, so nothing else reads it
        if (!m_directory.isEmpty())
            scan(m_directory, QString());
        else
            showCurrent(); // also restarts an animation that was released
    });
}

// ---------------------------------------------------------------- batch

void MainWindow::batchRename()
{
    QStringList paths = selectedPaths();
    if (paths.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    bool ok = false;
    const QString pattern = QInputDialog::getText(
        this, tr("Rename %n File(s)", nullptr, int(paths.size())),
        tr("New name. {name} = old name, {n} = number, {date} = date, {parent} = folder, "
           "{ext} = extension:"),
        QLineEdit::Normal, QStringLiteral("{name}_{n}"), &ok);
    if (!ok || pattern.isEmpty()) {
        resume();
        return;
    }
    QStringList names;
    for (int i = 0; i < paths.size(); ++i)
        names << Batch::expandName(pattern, QFileInfo(paths.at(i)), i + 1);
    const QString problem = Batch::checkNames(paths, names);
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, tr("Rename"), problem);
        resume();
        return;
    }
    m_view->releaseFile();
    {
        // A file takes a name another one of the list has now only after that one moved.
        QStringList orderedPaths, orderedNames;
        for (int i : Batch::renameOrder(paths, names)) {
            orderedPaths << paths.at(i);
            orderedNames << names.at(i);
        }
        paths = orderedPaths;
        names = orderedNames;
    }
    auto renamed = std::make_shared<QList<QPair<QString, QString>>>(); // old, new
    m_fileBusy = true;
    runWithProgress(
        this, &m_filePool, tr("Renaming…"), int(paths.size()),
        [paths, names, renamed](int i) -> QString {
            Ratings::waitForWrites(); // a rating being written goes with the file
            QString target;
            const QString error = FileOps::rename(paths.at(i), names.at(i), &target);
            if (error.isEmpty() && !target.isEmpty())
                renamed->append({paths.at(i), target});
            return error;
        },
        [this, renamed, resume](int, const QStringList &errors, bool) {
            m_fileBusy = false;
            for (const auto &[from, to] : std::as_const(*renamed)) {
                m_playlist.rename(from, to);
                if (m_shownPath == from)
                    m_shownPath = to;
            }
            if (!errors.isEmpty())
                QMessageBox::warning(this, tr("Rename"), errors.first());
            if (!renamed->isEmpty()) {
                const auto done = *renamed;
                pushUndo(tr("Rename"), [done] {
                    QString failure;
                    for (auto it = done.crbegin(); it != done.crend(); ++it) {
                        const QString error = FileOps::rename(it->second, QFileInfo(it->first).fileName());
                        if (!error.isEmpty() && failure.isEmpty())
                            failure = error;
                    }
                    return failure;
                });
            }
            showCurrent();
            resume();
        },
        &m_cancelTools);
}

void MainWindow::batchCopyMove(bool move)
{
    const QStringList paths = selectedPaths();
    if (paths.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    const QString folder = QFileDialog::getExistingDirectory(
        this, move ? tr("Move to Folder") : tr("Copy to Folder"),
        Settings::lastTarget.value(QFileInfo(paths.first()).absolutePath()));
    if (folder.isEmpty()) {
        resume();
        return;
    }
    Settings::lastTarget.set(folder);
    if (move)
        m_view->releaseFile();
    auto done = std::make_shared<QList<QPair<QString, QString>>>(); // old, new
    m_fileBusy = true;
    runWithProgress(
        this, &m_filePool, move ? tr("Moving…") : tr("Copying…"), int(paths.size()),
        [paths, folder, move, done](int i) -> QString {
            Ratings::waitForWrites();
            QString target;
            const QString error = move ? FileOps::moveTo(paths.at(i), folder, &target)
                                       : FileOps::copyTo(paths.at(i), folder, &target);
            if (error.isEmpty() && !target.isEmpty())
                done->append({paths.at(i), target});
            return error;
        },
        [this, done, move, resume](int, const QStringList &errors, bool) {
            m_fileBusy = false;
            if (move) {
                for (const auto &entry : std::as_const(*done))
                    m_playlist.remove(entry.first);
            }
            if (!errors.isEmpty())
                QMessageBox::warning(this, tr("Revelio"), errors.first());
            if (!done->isEmpty()) {
                const auto copied = *done;
                pushUndo(move ? tr("Move") : tr("Copy"), [copied, move] {
                    QString failure;
                    for (auto it = copied.crbegin(); it != copied.crend(); ++it) {
                        QString error;
                        if (move)
                            error = FileOps::moveTo(it->second, QFileInfo(it->first).absolutePath());
                        else if (!FileOps::moveToTrash(it->second).isEmpty())
                            error = QObject::tr("A copy could not be moved to the trash.");
                        if (!error.isEmpty() && failure.isEmpty())
                            failure = error;
                    }
                    return failure;
                });
            }
            showCurrent();
            resume();
        },
        &m_cancelTools);
}

void MainWindow::batchDelete(const QStringList &given, const QString &question)
{
    const QStringList paths = given.isEmpty() ? selectedPaths() : given;
    if (paths.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    if (QMessageBox::question(this, tr("Revelio"),
                              question.isEmpty() ? tr("Move %n file(s) to the trash?", nullptr, int(paths.size()))
                                                 : question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        resume();
        return;
    }
    m_view->releaseFile();
    // The files, then their sidecars: where each went (original, in trash).
    auto trashed = std::make_shared<FileOps::Trashed>();
    auto removed = std::make_shared<QStringList>();
    m_fileBusy = true;
    runWithProgress(
        this, &m_filePool, tr("Moving to the trash…"), int(paths.size()),
        [paths, trashed, removed](int i) -> QString {
            Ratings::waitForWrites();
            FileOps::Trashed kept;
            const QString error = FileOps::moveToTrash(paths.at(i), &kept);
            if (!error.isEmpty())
                return error;
            trashed->append(kept);
            removed->append(paths.at(i));
            return {};
        },
        [this, trashed, removed, resume](int, const QStringList &errors, bool) {
            m_fileBusy = false;
            for (const QString &path : std::as_const(*removed))
                m_playlist.remove(path);
            if (!errors.isEmpty())
                QMessageBox::warning(this, tr("Revelio"), errors.first());
            // The system tells where the file went, which makes undo possible.
            if (!trashed->isEmpty()) {
                const FileOps::Trashed restorable = *trashed;
                pushUndo(tr("Move to Trash"), [restorable] { return FileOps::restore(restorable); });
            }
            showCurrent();
            resume();
        },
        &m_cancelTools);
}

void MainWindow::batchConvert()
{
    const QStringList paths = selectedPaths();
    if (paths.isEmpty() || m_fileBusy)
        return;
    const auto resume = holdStill();
    ConvertDialog dialog(QFileInfo(paths.first()).absolutePath(), this);
    if (dialog.exec() != QDialog::Accepted) {
        resume();
        return;
    }
    const Batch::ConvertOptions options = dialog.options();
    auto written = std::make_shared<QStringList>();
    m_fileBusy = true;
    runWithProgress(
        this, &m_filePool, tr("Converting…"), int(paths.size()),
        [paths, options, written](int i) -> QString {
            QString target;
            const QString error = Batch::convert(paths.at(i), options, &target);
            if (error.isEmpty())
                written->append(target);
            return error;
        },
        [this, written, resume](int completed, const QStringList &errors, bool cancelled) {
            m_fileBusy = false;
            if (!errors.isEmpty())
                QMessageBox::warning(this, tr("Convert"), errors.first());
            else
                notify(cancelled ? tr("Stopped after %n file(s).", nullptr, completed)
                                                   : tr("Wrote %n file(s).", nullptr, int(written->size())),
                                         6000);
            if (!written->isEmpty()) {
                const auto files = *written;
                pushUndo(tr("Conversion"), [files] {
                    QString failure;
                    for (const QString &path : files) {
                        if (!QFile::moveToTrash(path) && failure.isEmpty())
                            failure = QObject::tr("%1 could not be moved to the trash.")
                                          .arg(QDir::toNativeSeparators(path));
                    }
                    return failure;
                });
            }
            rescan();
            resume();
        },
        &m_cancelTools);
}

// ---------------------------------------------------------------- sharing

void MainWindow::shareResized()
{
    if (!canActOnShownImage() || m_fileBusy)
        return;
    const QString path = m_shownPath;
    const auto resume = holdStill();
    const QStringList presets{tr("Small (1024 px)"), tr("Medium (1600 px)"), tr("Large (2560 px)")};
    const int sizes[] = {1024, 1600, 2560};
    bool ok = false;
    const QString choice = QInputDialog::getItem(
        this, tr("Resize for Sharing"),
        tr("Longest side. The copy has no metadata, so it also carries no location."), presets, 1,
        false, &ok);
    if (!ok) {
        resume();
        return;
    }
    const int side = sizes[qMax(0, int(presets.indexOf(choice)))];
    QMessageBox ask(QMessageBox::Question, tr("Resize for Sharing"), tr("What should be done with the smaller copy?"),
                    QMessageBox::NoButton, this);
    auto *clipboard = ask.addButton(tr("Copy to Clipboard"), QMessageBox::AcceptRole);
    auto *save = ask.addButton(tr("Save a Copy…"), QMessageBox::AcceptRole);
    ask.addButton(QMessageBox::Cancel);
    ask.exec();
    QAbstractButton *clicked = ask.clickedButton();
    if (clicked != static_cast<QAbstractButton *>(clipboard)
        && clicked != static_cast<QAbstractButton *>(save)) {
        resume();
        return;
    }
    const bool toClipboard = clicked == static_cast<QAbstractButton *>(clipboard);
    withFullImage([this, side, toClipboard, path, resume](const QImage &image) {
        QString target;
        if (!toClipboard) {
            QString suggestion = FileOps::copySuggestion(path);
            const QFileInfo info(suggestion);
            suggestion = info.dir().filePath(info.completeBaseName() + QStringLiteral("-%1.jpg").arg(side));
            target = QFileDialog::getSaveFileName(this, tr("Save a Copy"), suggestion,
                                                  tr("Images (*.jpg *.png *.webp)"));
            if (target.isEmpty()) {
                resume();
                return;
            }
        }
        // Scaling and encoding take their time: not on this thread.
        auto small = std::make_shared<QImage>();
        runFileOperation(
            [image, side, target, small] {
                QImage scaled = image;
                if (qMax(scaled.width(), scaled.height()) > side)
                    scaled = scaled.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                *small = FileOps::withoutText(scaled);
                return target.isEmpty() ? QString() : FileOps::save(scaled, target);
            },
            [this, toClipboard, small, resume](const QString &error) {
                if (!error.isEmpty()) {
                    QMessageBox::warning(this, tr("Save a Copy"), error);
                } else if (toClipboard) {
                    QApplication::clipboard()->setImage(*small);
                    notify(tr("Copied a %1 × %2 image.").arg(small->width()).arg(small->height()), 4000);
                }
                resume();
            });
    });
}

void MainWindow::contactSheetOfSelection()
{
    QStringList paths = selectedPaths();
    // One file selected (or none) means: the whole folder, up to a limit.
    constexpr int kMaxImages = 150;
    constexpr int kCell = 180;
    if (paths.size() < 2)
        paths = m_playlist.files();
    if (paths.isEmpty())
        return;
    if (paths.size() > kMaxImages)
        paths = paths.mid(0, kMaxImages);
    auto images = std::make_shared<QList<QImage>>();
    auto captions = std::make_shared<QStringList>();
    const auto resume = holdStill();
    runWithProgress(
        this, &m_toolPool, tr("Reading images…"), int(paths.size()),
        [paths, images, captions](int i) -> QString {
            const QImage image = ExtraFormats::loadAny(paths.at(i), kCell * 2);
            images->append(image);
            captions->append(QFileInfo(paths.at(i)).fileName());
            return image.isNull() ? QObject::tr("%1 could not be read.").arg(paths.at(i)) : QString();
        },
        [this, images, captions, resume](int, const QStringList &, bool) {
            resume();
            if (images->isEmpty())
                return;
            const QImage sheet = buildContactSheet(*images, *captions, 0, kCell);
            PreviewDialog dialog(tr("Contact Sheet"), sheet, this);
            dialog.exec();
        },
        &m_cancelTools);
}

void MainWindow::copyFileToClipboard()
{
    if (!canActOnShownFile())
        return;
    const QString path = m_shownPath;
    if (path.isEmpty() || m_fileBusy)
        return;
    auto put = [path] {
        auto *data = new QMimeData;
        data->setUrls({QUrl::fromLocalFile(path)});
        QApplication::clipboard()->setMimeData(data);
    };
    if (!Settings::warnGps.value()) {
        put();
        return;
    }
    // The file is shared as it is, including where the photo was taken; whether it says so is
    // read off this thread.
    auto location = std::make_shared<bool>(false);
    runFileOperation(
        [path, location] {
            *location = readExifSummary(path).hasGps;
            return QString();
        },
        [this, put, location](const QString &) {
            if (*location) {
                QMessageBox box(QMessageBox::Warning, tr("Location in This Photo"),
                                tr("This photo records where it was taken. Whoever receives the file can "
                                   "see the location.\n\nTo share without it, use Tools > Resize for "
                                   "Sharing, which leaves out all metadata."),
                                QMessageBox::NoButton, this);
                auto *again = new QCheckBox(tr("Do not warn again"));
                box.setCheckBox(again);
                QPushButton *copy = box.addButton(tr("Copy Anyway"), QMessageBox::AcceptRole);
                box.addButton(QMessageBox::Cancel);
                box.exec();
                if (box.clickedButton() != static_cast<QAbstractButton *>(copy))
                    return;
                if (again->isChecked())
                    Settings::warnGps.set(false);
            }
            put();
        });
}
