// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Tabs and the saved session.

#include "mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QSettings>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

void MainWindow::createTabs()
{
    auto *central = new QWidget;
    auto *box = new QVBoxLayout(central);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(0);
    m_tabBar = new QTabBar;
    m_tabBar->setObjectName(QStringLiteral("tabs"));
    m_tabBar->setAccessibleName(tr("Tabs"));
    m_tabBar->setDocumentMode(true);
    m_tabBar->setTabsClosable(true);
    m_tabBar->setMovable(true);
    m_tabBar->setExpanding(false);
    m_tabBar->setFocusPolicy(Qt::NoFocus); // arrow keys stay with navigation
    m_tabBar->addTab(tr("New Tab"));
    m_tabStates.append(TabState());
    m_tabBar->hide(); // shown from two tabs on
    box->addWidget(m_tabBar);
    box->addWidget(m_view, 1);
    setCentralWidget(central);

    connect(m_tabBar, &QTabBar::currentChanged, this, [this](int index) {
        if (!m_switchingTabs)
            switchToTab(index);
    });
    connect(m_tabBar, &QTabBar::tabCloseRequested, this, [this](int index) { closeTab(index); });
    connect(m_tabBar, &QTabBar::tabMoved, this, [this](int from, int to) {
        // The live state belongs to the tab that was current before the move.
        m_tabStates[m_currentTab] = captureTab();
        m_tabStates.move(from, to);
        m_currentTab = m_tabBar->currentIndex();
        scheduleSessionSave();
    });
}

void MainWindow::createTabActions(QMenu *file, QMenu *go)
{
    using K = QKeySequence;
    Q_UNUSED(go)
    file->addSeparator();
    command(file, "newTab", tr("New &Tab"), {K(Qt::CTRL | Qt::Key_T)}, [this] { newTab(); });
    command(file, "openInNewTab", tr("Open in New Ta&b…"), {K(Qt::CTRL | Qt::ALT | Qt::Key_O)}, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(
            this, tr("Open in New Tab"), QSettings().value("lastFolder", QDir::homePath()).toString());
        if (!files.isEmpty())
            newTab(files);
    });
    command(file, "closeTab", tr("&Close Tab"), {K(Qt::CTRL | Qt::Key_W)},
            [this] { closeTab(m_currentTab); });
    command(file, "nextTab", tr("Ne&xt Tab"), {K(Qt::CTRL | Qt::Key_Tab)}, [this] {
        if (tabCount() > 1)
            switchToTab((m_currentTab + 1) % tabCount());
    });
    command(file, "previousTab", tr("Pre&vious Tab"), {K(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab)}, [this] {
        if (tabCount() > 1)
            switchToTab((m_currentTab + tabCount() - 1) % tabCount());
    });
    file->addSeparator();
    command(file, "openUrl", tr("Open &URL…"), {K(Qt::CTRL | Qt::Key_U)}, [this] {
        bool ok = false;
        const QString text = QInputDialog::getText(this, tr("Open URL"),
                                                   tr("Address of an image (http or https):"),
                                                   QLineEdit::Normal, QString(), &ok)
                                 .trimmed();
        if (ok && !text.isEmpty())
            openUrl(QUrl::fromUserInput(text));
    });
}

int MainWindow::tabCount() const
{
    return m_tabStates.size();
}

MainWindow::TabState MainWindow::captureTab() const
{
    TabState state;
    state.files = m_playlist.allFiles();
    // A folder that is still being scanned has no list yet; remember where to land.
    state.current = m_playlist.current().isEmpty() ? m_selectAfterScan : m_playlist.current();
    state.directory = m_directory;
    state.nameFilter = m_playlist.filter();
    state.imageFilter = m_imageFilter;
    return state;
}

void MainWindow::applyTab(const TabState &state)
{
    cancelPendingWork();
    stopSlideshow();
    m_stepDirection = 0;
    m_imageFilter = state.imageFilter;
    m_directory = state.directory;
    m_selectAfterScan = state.directory.isEmpty() ? QString() : state.current;
    QStringList files;
    for (const QString &path : state.files) {
        if (QFileInfo::exists(path))
            files << path;
    }
    m_playlist.clear();
    m_playlist.set(files, state.current);
    m_playlist.setFilter(state.nameFilter);
    watch(m_directory);
    if (m_playlist.isEmpty() && m_directory.isEmpty()) {
        showEmpty();
    } else {
        if (!m_playlist.isEmpty())
            showCurrent();
        else
            showEmpty();
        if (!m_directory.isEmpty())
            scan(m_directory, state.current);
    }
    updateTabBar();
}

void MainWindow::switchToTab(int index)
{
    if (m_switchingTabs || index == m_currentTab || index < 0 || index >= tabCount())
        return;
    m_switchingTabs = true;
    m_tabStates[m_currentTab] = captureTab();
    m_currentTab = index;
    m_tabBar->setCurrentIndex(index);
    m_switchingTabs = false;
    applyTab(m_tabStates.at(index));
}

void MainWindow::newTab(const QStringList &paths)
{
    m_switchingTabs = true;
    m_tabStates[m_currentTab] = captureTab();
    m_tabStates.append(TabState());
    const int index = m_tabBar->addTab(tr("New Tab"));
    m_tabBar->setCurrentIndex(index);
    m_currentTab = index;
    m_switchingTabs = false;
    applyTab(TabState());
    if (!paths.isEmpty())
        open(paths);
}

void MainWindow::closeTab(int index)
{
    if (index < 0 || index >= tabCount())
        return;
    if (tabCount() == 1) {
        close(); // the last tab is the window
        return;
    }
    m_switchingTabs = true;
    m_tabStates[m_currentTab] = captureTab();
    const bool wasCurrent = index == m_currentTab;
    m_tabStates.removeAt(index);
    m_tabBar->removeTab(index);
    int current = m_currentTab;
    if (index < current)
        --current;
    else if (wasCurrent)
        current = qMin(index, tabCount() - 1);
    m_currentTab = current;
    m_tabBar->setCurrentIndex(current);
    m_switchingTabs = false;
    if (wasCurrent)
        applyTab(m_tabStates.at(current));
    updateTabBar();
    scheduleSessionSave();
}

void MainWindow::updateTabTitle()
{
    if (!m_tabBar)
        return;
    QString text = tr("New Tab");
    QString tip;
    if (!m_shownPath.isEmpty()) {
        text = QFileInfo(m_shownPath).fileName();
        tip = QDir::toNativeSeparators(m_shownPath);
    } else if (!m_directory.isEmpty()) {
        text = QDir(m_directory).dirName();
        tip = QDir::toNativeSeparators(m_directory);
    }
    m_tabBar->setTabText(m_currentTab, text);
    m_tabBar->setTabToolTip(m_currentTab, tip);
    scheduleSessionSave();
}

void MainWindow::updateTabBar()
{
    if (m_tabBar)
        m_tabBar->setVisible(tabCount() > 1 && !isFullScreen());
}

// ---------------------------------------------------------------- session

void MainWindow::scheduleSessionSave(bool cancel)
{
    static QTimer *timer = nullptr;
    if (!timer) {
        timer = new QTimer(qApp);
        timer->setSingleShot(true);
        timer->setInterval(1500);
        connect(timer, &QTimer::timeout, qApp, [] { saveSessionNow(); });
    }
    if (cancel)
        timer->stop();
    else if (QSettings().value("session/restoreTabs", false).toBool())
        timer->start();
}

void MainWindow::saveSessionNow()
{
    constexpr int kMaximumListed = 500;
    QJsonArray windows;
    const auto all = openWindows();
    for (MainWindow *window : all) {
        if (!window->isVisible())
            continue;
        QJsonArray tabs;
        for (int i = 0; i < window->tabCount(); ++i) {
            const TabState state = i == window->m_currentTab ? window->captureTab()
                                                             : window->m_tabStates.at(i);
            QJsonObject tab;
            tab["directory"] = state.directory;
            tab["current"] = state.current;
            tab["nameFilter"] = state.nameFilter;
            tab["filter"] = state.imageFilter.toText();
            if (state.directory.isEmpty())
                tab["files"] = QJsonArray::fromStringList(state.files.mid(0, kMaximumListed));
            tabs.append(tab);
        }
        QJsonObject object;
        object["tabs"] = tabs;
        object["active"] = window->m_currentTab;
        windows.append(object);
    }
    QSettings().setValue("session/windows",
                         QString::fromUtf8(QJsonDocument(windows).toJson(QJsonDocument::Compact)));
}

void MainWindow::restoreTabs(const QJsonObject &window)
{
    const QJsonArray tabs = window["tabs"].toArray();
    if (tabs.isEmpty())
        return;
    const int active = qBound(0, window["active"].toInt(), int(tabs.size()) - 1);
    // Only the active tab is opened now; the others wait, as tabs do, until they are chosen.
    QList<TabState> states;
    for (const QJsonValue &value : tabs) {
        const QJsonObject tab = value.toObject();
        TabState state;
        state.imageFilter = ImageFilter::fromText(tab["filter"].toString());
        state.nameFilter = tab["nameFilter"].toString();
        state.current = tab["current"].toString();
        const QString directory = tab["directory"].toString();
        if (!directory.isEmpty() && QFileInfo(directory).isDir()) {
            state.directory = directory;
            if (QFileInfo::exists(state.current))
                state.files = {state.current}; // shown while the folder is read
        } else {
            const QJsonArray listed = tab["files"].toArray();
            for (const QJsonValue &file : listed)
                state.files << file.toString();
        }
        states << state;
    }

    m_switchingTabs = true;
    for (int i = 0; i < states.size(); ++i) {
        if (i > 0) {
            m_tabStates.append(states.at(i));
            m_tabBar->addTab(QString());
        } else {
            m_tabStates[0] = states.at(0);
        }
        const TabState &state = states.at(i);
        const QString shown = !state.current.isEmpty() ? state.current : state.directory;
        m_tabBar->setTabText(i, shown.isEmpty() ? tr("New Tab")
                                 : state.current.isEmpty() ? QDir(shown).dirName() : QFileInfo(shown).fileName());
        m_tabBar->setTabToolTip(i, QDir::toNativeSeparators(shown));
    }
    m_currentTab = active;
    m_tabBar->setCurrentIndex(active);
    m_switchingTabs = false;

    const TabState &state = states.at(active);
    m_imageFilter = state.imageFilter;
    m_playlist.setFilter(state.nameFilter);
    if (!state.directory.isEmpty()) {
        m_selectAfterScan = state.current;
        open({state.directory});
    } else if (!state.files.isEmpty()) {
        openCollection(state.files, tr("Restored"), state.current);
    }
    updateTabBar();
}

bool MainWindow::restoreSession()
{
    const QJsonArray windows = QJsonDocument::fromJson(
        QSettings().value("session/windows").toString().toUtf8()).array();
    if (windows.isEmpty())
        return false;
    bool first = true;
    for (const QJsonValue &value : windows) {
        MainWindow *target = this;
        if (!first) {
            target = new MainWindow;
            target->setAttribute(Qt::WA_DeleteOnClose);
            target->show();
        }
        target->restoreTabs(value.toObject());
        first = false;
    }
    return true;
}
