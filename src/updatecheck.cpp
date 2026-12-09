// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "updatecheck.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace UpdateCheck {

QUrl apiUrl()
{
    return QUrl(QStringLiteral("https://api.github.com/repos/pyprism/Revelio/releases/latest"));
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

Release parse(const QByteArray &json)
{
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    const QString tag = object.value(QStringLiteral("tag_name")).toString();
    const QString page = object.value(QStringLiteral("html_url")).toString();
    if (numbers(tag).isEmpty() || !page.startsWith(releasesPrefix()))
        return {};
    // A draft or a pre-release is not what "latest" should offer.
    if (object.value(QStringLiteral("draft")).toBool() || object.value(QStringLiteral("prerelease")).toBool())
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
