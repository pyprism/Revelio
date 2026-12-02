// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "imageloader.h"
#include "imageview.h"
#include "playlist.h"

#include <QDateTime>
#include <QMainWindow>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <functional>
#include <optional>

class HistogramWidget;
class QAction;
class QDockWidget;
class QFileSystemWatcher;
class QLabel;
class QMenu;
class QTreeWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    // The window that files from outside (another instance, "Open With")
    // belong to: the last one used that is still visible.
    static MainWindow *target();
    static void openExternally(const QStringList &paths);
    ~MainWindow() override;

    // A single file browses its folder; several files browse only themselves.
    void open(const QStringList &paths);
    void startSlideshow(int intervalSeconds = 0);
    void stopSlideshow();
    // Command-line options apply to one run, so they are not remembered.
    void setRecursive(bool recursive, bool remember = true);
    void setSort(SortKey key, bool remember = true);
    void setZoomPercent(double percent);
    void setPreload(bool preload) { m_preload = preload; }
    void enterFullScreen();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QAction *command(QMenu *menu, const QString &id, const QString &text,
                     const QList<QKeySequence> &shortcuts, std::function<void()> handler = {});
    void createPanels();
    void createActions();
    void applySettings();

    void scan(const QString &directory, const QString &current);
    void rescan();
    void resort(bool remember = true);
    void cancelPendingWork();
    void watchShownFile();
    void reloadShownFile();
    void watch(const QString &directory);
    void showCurrent();
    void showEmpty(const QString &message = QString());
    void imageLoaded(const LoadResult &result);
    void preloadNeighbors();
    QSize decodeBound() const;
    void updateStatus();
    void updateHistogram();
    void releaseMemory();

    void openFileDialog();
    void openFolderDialog();
    void addRecent(const QString &path);
    void fillRecentMenu(QMenu *menu);
    void withFullImage(std::function<void(const QImage &)> use);
    void renameFile();
    void copyOrMove(bool move);
    void removeFile(bool permanently);
    // Stops the slideshow and rescans while a dialog or file operation is
    // under way, so that what the user chose cannot change underneath.
    std::function<void()> holdStill();
    bool canActOnShownImage() const;
    // Runs a file operation off the interface thread. Only one at a time.
    void runFileOperation(std::function<QString()> work, std::function<void(const QString &)> done);
    void forgetFile(const QString &path);
    void saveCopy();
    void findCommand();
    void openMap();
    void showMap(const std::optional<std::pair<double, double>> &position);
    void print();
    void slideshowStep();
    void findDuplicates(bool similar);
    void compare();
    void toggleFullScreen();
    void preferences();
    void about();

    ImageView *m_view;
    QLabel *m_status;
    QLabel *m_pixel;
    QDockWidget *m_metadataDock = nullptr;
    QDockWidget *m_histogramDock = nullptr;
    QTreeWidget *m_metadata = nullptr;
    HistogramWidget *m_histogram = nullptr;

    ImageLoader m_loader;
    // Separate threads, so that a long job of one kind does not hold up another.
    QThreadPool m_scanPool;   // folder scans and sorting
    QThreadPool m_decodePool; // full-resolution decodes
    QThreadPool m_toolPool;   // duplicate search
    QThreadPool m_filePool;   // trash, rename, copy, move
    std::atomic_bool m_cancelTools{false};
    bool m_fileBusy = false;
    quint64 m_scanGeneration = 0;
    quint64 m_sortGeneration = 0;
    bool m_scanPending = false;
    QTimer m_reloadTimer;
    QDateTime m_shownModified;
    qint64 m_shownSize = -1;
    Playlist m_playlist;
    ScanOptions m_options;
    QString m_directory; // folder being browsed; empty for an explicit file list
    QString m_shownPath;
    bool m_loadingFull = false;
    bool m_preload = true;
    QFileSystemWatcher *m_watcher;
    QTimer m_rescanTimer;

    QTimer m_slideshow;
    bool m_slideshowEnteredFullScreen = false;

    QList<QAction *> m_commands; // configurable shortcuts
    QList<QAction *> m_sortActions;
    QAction *m_recursiveAction = nullptr;
    QAction *m_shuffle = nullptr;
};
