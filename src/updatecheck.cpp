// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "updatecheck.h"

#include <QRegularExpression>

namespace UpdateCheck {

QUrl latestUrl()
{
    return QUrl(QStringLiteral("https://github.com/pyprism/Revelio/releases/latest"));
}

QString releasesPrefix()
{
    return QStringLiteral("https://github.com/pyprism/Revelio/releases/");
}

namespace {
QList<int> numbers(const QString &version)
{
    static const QRegularExpression pattern(QStringLiteral("^v?(\\d+)\\.(\\d+)\\.(\\d+)"));
    const QRegularExpressionMatch match = pattern.match(version.trimmed());
    if (!match.hasMatch())
        return {};
    return {match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt()};
}
} // namespace

Release parse(const QUrl &location)
{
    const QString page = location.toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
    const QString marker = releasesPrefix() + QStringLiteral("tag/");
    if (!page.startsWith(marker))
        return {};
    const QString tag = page.mid(marker.size());
    if (tag.contains(QLatin1Char('/')) || numbers(tag).isEmpty())
        return {};
    Release release;
    release.version = tag.startsWith(QLatin1Char('v')) ? tag.mid(1) : tag;
    release.page = QUrl(page);
    return release;
}

bool isNewer(const QString &latest, const QString &current)
{
    const QList<int> a = numbers(latest), b = numbers(current);
    return !a.isEmpty() && !b.isEmpty() && a > b;
}

} // namespace UpdateCheck
