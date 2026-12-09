// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QString>
#include <QUrl>

// "Check for Updates": one request to the list of releases of the project, made only when the
// user asks for it and agrees to it. These parts hold no network code, so that they can be tested.
namespace UpdateCheck {

// Where the latest release is asked for: the page GitHub redirects to the page of the newest
// release. Not the API, whose limit for programs without an account (60 an hour for all of an
// address) is often used up.
QUrl latestUrl();
QString releasesPrefix();

struct Release
{
    QString version; // 1.2.3, without a leading v
    QUrl page;       // the page of the release, on the project's own releases
    bool valid() const { return !version.isEmpty() && page.isValid(); }
};

// Reads where latestUrl() redirects to. Invalid for anything but the page of a release of this
// project (under releasesPrefix(), ending in a version tag).
Release parse(const QUrl &location);

// Whether `latest` is a later version than `current`. "1.2.3-dev" counts as 1.2.3.
bool isNewer(const QString &latest, const QString &current);

} // namespace UpdateCheck
