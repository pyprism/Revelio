// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Opening an image from an http or https address. The only network access in
// Revelio, and it happens only after the user asked for this one address.

#include "extraformats.h"
#include "mainwindow.h"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTimer>
#include <QTemporaryDir>

namespace {
constexpr qint64 kMaximumDownload = 100LL * 1024 * 1024;
constexpr int kTimeoutMs = 30000;

// A short name for the file in the temporary folder, from the last part of the path.
QString fileNameFor(const QUrl &url)
{
    QString name = QFileInfo(url.path()).fileName();
    name.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9._ -]")));
    name = name.left(80);
    return name.isEmpty() ? QStringLiteral("image") : name;
}
}

void MainWindow::openUrl(const QUrl &url, bool askFirst)
{
    const bool web = url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");
    if (!url.isValid() || !web || url.host().isEmpty()) {
        QMessageBox::warning(this, tr("Open URL"), tr("Only http and https addresses can be opened."));
        return;
    }
    if (!url.userInfo().isEmpty()) {
        QMessageBox::warning(this, tr("Open URL"),
                             tr("Addresses with a user name or password are not supported."));
        return;
    }
    if (m_download) {
        notify(tr("A download is already running."), 4000);
        return;
    }
    if (askFirst
        && QMessageBox::question(this, tr("Open URL"),
               tr("Revelio will connect to %1 and download this image:\n\n%2\n\nNothing else is sent. "
                  "Continue?").arg(url.host(), url.toString(QUrl::RemoveUserInfo)),
               QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
               != QMessageBox::Yes)
        return;

    if (!m_downloads)
        m_downloads = std::make_unique<QTemporaryDir>();
    if (!m_downloads->isValid()) {
        QMessageBox::warning(this, tr("Open URL"), tr("A temporary folder could not be created."));
        return;
    }
    if (!m_network)
        m_network = new QNetworkAccessManager(this);

    QNetworkRequest request(url);
    // Follow redirects, but never from https to http.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(kTimeoutMs);
    // Nothing about the user or the computer goes in the request.
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Revelio"));
    request.setRawHeader("Accept", "image/*");

    QNetworkReply *reply = m_network->get(request);
    m_download = reply;
    auto file = std::make_shared<QFile>(m_downloads->filePath(
        QStringLiteral("download-%1").arg(quintptr(reply), 0, 16)));
    if (!file->open(QIODevice::WriteOnly)) {
        reply->abort();
        reply->deleteLater();
        QMessageBox::warning(this, tr("Open URL"), tr("The download could not be stored."));
        return;
    }

    auto *progress = new QProgressDialog(tr("Downloading from %1…").arg(url.host()), tr("Cancel"), 0, 0, this);
    progress->setWindowTitle(tr("Open URL"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(500);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::downloadProgress, progress, [progress](qint64 received, qint64 total) {
        progress->setMaximum(total > 0 ? int(qMin<qint64>(total, INT_MAX)) : 0);
        progress->setValue(int(qMin<qint64>(received, INT_MAX)));
    });
    // Closing the dialog must not count as "cancel" once the download is over.
    connect(reply, &QNetworkReply::finished, progress, [progress] {
        QObject::disconnect(progress, &QProgressDialog::canceled, nullptr, nullptr);
        progress->close();
    });

    connect(reply, &QNetworkReply::readyRead, this, [reply, file] {
        const QByteArray chunk = reply->readAll();
        if (file->size() + chunk.size() > kMaximumDownload) {
            reply->setProperty("tooLarge", true);
            // Not from inside the reply's own signal: abort once it is back in its loop.
            QTimer::singleShot(0, reply, [reply] { reply->abort(); });
            return;
        }
        file->write(chunk);
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, url] {
        file->close();
        // Questions and message boxes run an event loop of their own; not from inside the
        // reply's signal, where it could still be working (it is, after abort()).
        QTimer::singleShot(0, this, [this, reply = QPointer<QNetworkReply>(reply), url] {
            if (reply)
                downloadFinished(reply, url);
        });
    });
    // A declared size over the limit is refused before anything is stored.
    connect(reply, &QNetworkReply::metaDataChanged, this, [reply] {
        const qint64 length = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        if (length > kMaximumDownload) {
            reply->setProperty("tooLarge", true);
            QTimer::singleShot(0, reply, [reply] { reply->abort(); });
        }
    });
}

void MainWindow::downloadFinished(QNetworkReply *reply, const QUrl &url)
{
    reply->deleteLater();
    // A slideshow asked for with the address starts once the image has come, if it does.
    const auto slideshow = std::exchange(m_slideshowAfterDownload, std::nullopt);
    const QString stored = m_downloads ? m_downloads->filePath(
        QStringLiteral("download-%1").arg(quintptr(reply), 0, 16)) : QString();
    auto fail = [&](const QString &text) {
        QFile::remove(stored);
        if (!text.isEmpty())
            QMessageBox::warning(this, tr("Open URL"), text);
    };
    if (reply->property("tooLarge").toBool()) {
        fail(tr("The file is larger than %1 MB and was not downloaded.").arg(kMaximumDownload / 1024 / 1024));
        return;
    }
    if (reply->error() == QNetworkReply::OperationCanceledError) {
        fail(QString()); // the user cancelled
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        fail(tr("The download failed: %1").arg(reply->errorString()));
        return;
    }
    // Is it a picture Revelio can show?
    // Not kept open: Windows cannot rename a file that is still open.
    QByteArray format = QImageReader::imageFormat(stored);
    if (format.isEmpty()) {
        QFile head(stored);
        if (head.open(QIODevice::ReadOnly))
            format = ExtraFormats::suffixFromContent(head.read(64));
    } // closed again here
    if (format.isEmpty()) {
        fail(tr("That address is not an image Revelio can read."));
        return;
    }
    QString name = fileNameFor(url);
    if (QFileInfo(name).suffix().toLower() != QString::fromLatin1(format).toLower())
        name += QLatin1Char('.') + QString::fromLatin1(format);
    const QString target = m_downloads->filePath(name);
    QFile::remove(target);
    if (!QFile::rename(stored, target)) {
        fail(tr("The download could not be stored."));
        return;
    }
    openCollection({target}, tr("Downloaded from %1").arg(url.host()));
    if (slideshow) {
        m_slideshowWhenReady = *slideshow;
        startSlideshowWhenReady();
    }
}
