// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

// "Check for Updates": one request to the list of releases of the project, made only when the
// user asks for it and agrees to it. These parts hold no network code, so that they can be tested.
namespace UpdateCheck {

// Where the latest release is asked for, and the only pages that are offered afterwards.
QUrl apiUrl();
QString releasesPrefix();

struct Release
{
    QString version; // 1.2.3, without a leading v
    QUrl page;       // the page of the release, on the project's own releases
    bool valid() const { return !version.isEmpty() && page.isValid(); }
};

// Reads the answer of the API. Invalid for anything that is not a release of this project:
// the page is taken from the answer only if it is under releasesPrefix().
Release parse(const QByteArray &json);

// Whether `latest` is a later version than `current`. "1.2.3-dev" counts as 1.2.3.
bool isNewer(const QString &latest, const QString &current);

} // namespace UpdateCheck
