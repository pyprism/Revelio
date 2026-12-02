// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QStringList>

#include <atomic>
#include <functional>

class QThreadPool;
class QWidget;

// Runs step(0) ... step(count - 1) on a pool thread, one after the other, and
// shows a progress dialog with a Cancel button once the work takes a moment.
// A step returns an error message, or an empty string on success. `finished`
// runs on the interface thread with the number of steps that ran, the errors,
// and whether the work was cancelled. `stop` is an optional second reason to
// quit early, for example because the window is closing.
void runWithProgress(QWidget *parent, QThreadPool *pool, const QString &title, int count,
                     std::function<QString(int index)> step,
                     std::function<void(int completed, const QStringList &errors, bool cancelled)> finished,
                     const std::atomic_bool *stop = nullptr);
