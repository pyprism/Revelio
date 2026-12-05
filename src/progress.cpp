// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "progress.h"

#include <QApplication>
#include <QPointer>
#include <QProgressDialog>
#include <QThreadPool>

#include <memory>

void runWithProgress(QWidget *parent, QThreadPool *pool, const QString &title, int count,
                     std::function<QString(int)> step,
                     std::function<void(int, const QStringList &, bool)> finished,
                     const std::atomic_bool *stop)
{
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto *dialog = new QProgressDialog(title, QObject::tr("Cancel"), 0, count, parent);
    dialog->setWindowTitle(QObject::tr("Revelio"));
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setMinimumDuration(400); // quick jobs never show it
    dialog->setAutoClose(false);
    dialog->setAutoReset(false);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    QObject::connect(dialog, &QProgressDialog::canceled, dialog, [cancel] { *cancel = true; });
    const QPointer<QProgressDialog> shown(dialog);
    const QPointer<QWidget> owner(parent); // the result is for it only while it exists

    pool->start([=] {
        QStringList errors;
        int completed = 0;
        for (int i = 0; i < count; ++i) {
            if (*cancel || (stop && *stop))
                break;
            const QString problem = step(i);
            if (!problem.isEmpty())
                errors << problem;
            ++completed;
            QMetaObject::invokeMethod(qApp, [shown, completed] {
                if (shown)
                    shown->setValue(completed);
            }, Qt::QueuedConnection);
        }
        const bool cancelled = *cancel || (stop && *stop && completed < count);
        QMetaObject::invokeMethod(qApp, [shown, owner, finished, completed, errors, cancelled] {
            if (shown)
                shown->close();
            if (owner)
                finished(completed, errors, cancelled);
        }, Qt::QueuedConnection);
    });
}
