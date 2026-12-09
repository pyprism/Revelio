// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Opening what was asked for from outside the window: the command line, another
// instance, Finder and drag and drop.

#include "mainwindow.h"

#include "clitool.h"

#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QNetworkReply>
#include <QUrl>

#include <functional>

void MainWindow::openFromOutside(const CommandLine::Request &request)
{
    MainWindow *window = target();
    if (!window)
        return;
    window->show();
    window->raise();
    window->activateWindow();
    window->openRequest(request);
}

void MainWindow::openExternally(const QStringList &paths)
{
    CommandLine::Request request;
    for (const QString &path : paths) {
        if (path.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
            || path.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
            if (request.urls.isEmpty()) // one download at a time
                request.urls << path;
        } else {
            request.paths << path;
        }
    }
    openFromOutside(request);
}

void MainWindow::openRequest(const CommandLine::Request &request)
{
    using CommandLine::View;
    // Options first: they decide how the folders below are read and shown.
    if (request.noPreload)
        setPreload(false);
    if (request.recursive)
        setRecursive(true, false);
    if (request.sort)
        setSort(*request.sort, false);
    if (request.descending)
        setDescending(true, false);
    switch (request.view) {
    case View::Saved:
        break;
    case View::Fit:
        setViewForThisRun(ImageView::Fit::Window);
        break;
    case View::FitWidth:
        setViewForThisRun(ImageView::Fit::Width);
        break;
    case View::FitHeight:
        setViewForThisRun(ImageView::Fit::Height);
        break;
    case View::Zoom:
        setViewForThisRun(ImageView::Fit::Window, request.zoomPercent);
        break;
    }
    if (request.fullScreen)
        enterFullScreen();
    if (request.shuffle)
        m_shuffle->setChecked(true);

    QStringList files, folders;
    for (const QString &path : request.paths)
        (QFileInfo(path).isDir() ? folders : files) << path;
    // Files given together keep their order, unless an order was asked for.
    if ((request.sort || request.descending) && files.size() > 1)
        Playlist::sort(files, m_options.key, m_options.descending);

    // The first part opens in the current tab, each further one in a new tab.
    int first = -1;
    auto place = [this, &first](const std::function<void()> &show) {
        if (first < 0)
            first = m_currentTab;
        else
            newTab();
        show();
    };
    if (!request.standardInputFile.isEmpty()) {
        // Shown on its own: its temporary folder holds nothing else worth browsing.
        place([&] { openCollection({request.standardInputFile}, tr("Image from standard input")); });
    }
    if (!files.isEmpty()) {
        m_gathering = request.gather;
        place([&] { open(files); });
        m_gathering = false;
    }
    for (const QString &folder : std::as_const(folders))
        place([&] { open({folder}); });
    // A slideshow asked for with a web address runs on what is downloaded, in its own tab:
    // not on what the window showed before, and not before the image is there.
    const bool slideshowOfDownload = request.slideshow && !request.urls.isEmpty();
    if (!request.urls.isEmpty()) {
        if (first >= 0)
            newTab(); // the download lands in a tab of its own
        if (slideshowOfDownload)
            m_slideshowAfterDownload = std::chrono::milliseconds(request.intervalMs);
        openUrl(QUrl(request.urls.constFirst()));
        if (!m_download) // refused or declined: no download will come to start it
            m_slideshowAfterDownload.reset();
    } else if (first >= 0) {
        switchToTab(first);
    }

    if (request.slideshow && !slideshowOfDownload) {
        m_slideshowWhenReady = std::chrono::milliseconds(request.intervalMs);
        startSlideshowWhenReady();
    }
}

void MainWindow::installCommandLineTool()
{
    const QString title = tr("Command Line Tool");
    const QString link = QDir::toNativeSeparators(CommandLineTool::link());
    if (!CommandLineTool::isInstalled()
        && QMessageBox::question(this, title,
                                 tr("Install the revelio command as %1, so that Revelio can be started "
                                    "from a terminal?\n\nYou may be asked for an administrator's password.")
                                     .arg(link))
               != QMessageBox::Yes)
        return;
    // Linking may ask for an administrator's password and waits for the answer: not on this thread.
    auto finish = [this, title, link](const QString &error) {
        if (!error.isEmpty()) {
            QMessageBox::warning(this, title, error);
            return;
        }
        QString text = tr("The revelio command is installed as %1. In a new terminal window, "
                          "type revelio --help to see what it can do.").arg(link);
        if (!CommandLineTool::linkFolderIsOnPath())
            text += QStringLiteral("\n\n")
                    + tr("%1 is not on your PATH yet. Add it in your shell's settings, or log in again "
                         "if your system adds it when it exists.")
                          .arg(QDir::toNativeSeparators(QFileInfo(CommandLineTool::link()).absolutePath()));
        QMessageBox::information(this, title, text);
    };
    if (CommandLineTool::isInstalled()) {
        finish(QString());
        return;
    }
    if (m_fileBusy)
        return;
    runFileOperation([] { return CommandLineTool::install(); }, finish);
}
