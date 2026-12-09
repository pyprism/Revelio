// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Opening an image from an http or https address. The only network access in
// Revelio, and it happens only after the user asked for this one address.

#include "extraformats.h"
#include "mainwindow.h"
#include "updatecheck.h"

#include <algorithm>

#include <QApplication>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressDialog>
#include <QPushButton>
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
    {
        // The same format has more than one suffix: photo.jpg is a "jpeg", photo.tif a "tiff".
        const QString suffix = QFileInfo(name).suffix().toLower();
        const QString kind = QString::fromLatin1(format).toLower();
        const auto same = [&](std::initializer_list<const char *> names) {
            const auto has = [](const QString &text, const std::initializer_list<const char *> &list) {
                return std::any_of(list.begin(), list.end(),
                                   [&text](const char *entry) { return text == QLatin1String(entry); });
            };
            return has(suffix, names) && has(kind, names);
        };
        if (suffix != kind && !same({"jpg", "jpeg", "jpe"}) && !same({"tif", "tiff"}))
            name += QLatin1Char('.') + kind;
    }
    // An earlier download of the same name may be on show in another tab: never replace it.
    QString target = m_downloads->filePath(name);
    for (int copy = 2; QFileInfo::exists(target); ++copy) {
        const QFileInfo parts(name);
        target = m_downloads->filePath(QStringLiteral("%1-%2.%3").arg(parts.completeBaseName()).arg(copy)
                                           .arg(parts.suffix()));
    }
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

// ---------------------------------------------------------------- updates

// Only when asked for, and after the user agrees: one request for the latest release of the
// project, nothing in it about the user or the computer, no answer larger than a page of text.
void MainWindow::checkForUpdates()
{
    if (m_updateCheck)
        return;
    const QUrl api = UpdateCheck::apiUrl();
    if (QMessageBox::question(this, tr("Check for Updates"),
            tr("Revelio will connect to %1 and ask for the latest release of the project. Nothing "
               "else is sent. Continue?").arg(api.host()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest request(api);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(3);
    request.setTransferTimeout(kTimeoutMs / 3);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Revelio"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *reply = m_network->get(request);
    m_updateCheck = reply;
    notify(tr("Looking for updates…"), 15000);
    constexpr qint64 kMaximumAnswer = 1024 * 1024;
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > kMaximumAnswer)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        clearNotice();
        // Message boxes run an event loop: not from inside the reply's own signal.
        const QByteArray body = reply->error() == QNetworkReply::NoError ? reply->read(kMaximumAnswer) : QByteArray();
        const bool failed = reply->error() != QNetworkReply::NoError;
        const QString why = reply->errorString();
        QTimer::singleShot(0, this, [this, body, failed, why] {
            const QString title = tr("Check for Updates");
            if (failed) {
                QMessageBox::warning(this, title, tr("The check failed: %1").arg(why));
                return;
            }
            const UpdateCheck::Release release = UpdateCheck::parse(body);
            if (!release.valid()) {
                QMessageBox::warning(this, title, tr("The answer was not a release of Revelio."));
                return;
            }
            const QString current = QApplication::applicationVersion();
            if (!UpdateCheck::isNewer(release.version, current)) {
                QMessageBox::information(this, title,
                    tr("Revelio %1 is the latest release. You have %2.").arg(release.version, current));
                return;
            }
            QMessageBox ask(QMessageBox::Information, title,
                            tr("Revelio %1 is available. You have %2.").arg(release.version, current),
                            QMessageBox::NoButton, this);
            QPushButton *open = ask.addButton(tr("Open Download Page"), QMessageBox::AcceptRole);
            ask.addButton(tr("Later"), QMessageBox::RejectRole);
            ask.exec();
            if (ask.clickedButton() == static_cast<QAbstractButton *>(open))
                QDesktopServices::openUrl(release.page); // the browser, not Revelio, fetches it
        });
    });
}
