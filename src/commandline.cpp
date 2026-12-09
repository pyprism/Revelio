// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "commandline.h"

#include <QCommandLineParser>
#include <QDir>
#include <QJsonArray>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace CommandLine {

namespace {

struct Option
{
    QStringList names; // a one-letter name first, if there is one
    QString value;     // the name of its value, or empty for a switch
    QString help;      // may hold a line break; empty for an earlier spelling
    QString group;     // empty: not shown in the help
};

const QList<Option> &options()
{
    static const QList<Option> list{
        {{"f", "fullscreen"}, {}, "Start in full screen", "Viewing"},
        {{"z", "zoom"}, "level", "A percentage (150 or 150%), or fit, width or height", "Viewing"},
        {{"s", "slideshow"}, {}, "Start a slideshow", "Viewing"},
        {{"t", "interval"}, "seconds", "Seconds per image; starts a slideshow", "Viewing"},
        {{"shuffle"}, {}, "Start a slideshow in random order", "Viewing"},
        {{"r", "recursive"}, {}, "Include subfolders", "Browsing"},
        {{"sort"}, "field", "Sort by name, modified, created, captured,\nsize, dimensions or type", "Browsing"},
        {{"descending"}, {}, "Sort from last to first", "Browsing"},
        {{"n", "new-window"}, {}, "Open a new window even if Revelio is running", "Startup"},
        {{"portable"}, {}, "Keep settings in revelio-data next to the program", "Startup"},
        {{"no-preload"}, {}, "Do not preload neighboring images", "Startup"},
        {{"h", "?", "help"}, {}, "Show this help", "Information"},
        {{"v", "version"}, {}, "Show the version, Qt's and the image decoders", "Information"},
        {{"list-formats"}, {}, "List the file types this build can read", "Information"},
        // Earlier spellings, still read.
        {{"fit"}, {}, {}, {}},
        {{"slideshow-interval"}, "seconds", {}, {}},
        {{"folder"}, "path", {}, {}},
        {{"help-all"}, {}, {}, {}},
        // What Windows' "Open" verb passes, one process per selected file.
        {{"gather"}, {}, {}, {}},
    };
    return list;
}

QStringList longNames(bool shownOnly)
{
    QStringList names;
    for (const Option &option : options()) {
        if (!shownOnly || !option.group.isEmpty())
            names << option.names.constLast();
    }
    return names;
}

int distance(const QString &a, const QString &b)
{
    QList<int> row(b.size() + 1);
    for (int j = 0; j < row.size(); ++j)
        row[j] = j;
    for (int i = 1; i <= a.size(); ++i) {
        int diagonal = row[0];
        row[0] = i;
        for (int j = 1; j < row.size(); ++j) {
            const int above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = above;
        }
    }
    return row.constLast();
}

// The candidate the word was probably meant to be: the only one it begins, or one
// within two typing mistakes.
QString closest(const QString &word, const QStringList &candidates)
{
    if (word.size() >= 3) {
        QStringList starting;
        for (const QString &candidate : candidates) {
            if (candidate.startsWith(word))
                starting << candidate;
        }
        if (starting.size() == 1)
            return starting.constFirst();
    }
    QString best;
    int bestDistance = 3;
    for (const QString &candidate : candidates) {
        const int d = distance(word, candidate);
        if (d < bestDistance && d < candidate.size()) {
            best = candidate;
            bestDistance = d;
        }
    }
    return best;
}

const QStringList &sortFields()
{
    // In the order of SortKey.
    static const QStringList fields{"name", "modified", "size", "created", "dimensions", "type", "captured"};
    return fields;
}

} // namespace

QStringList optionNames()
{
    return longNames(true);
}

bool isQtOption(const QString &argument, bool *takesValue)
{
    // What QGuiApplication and QApplication read themselves, with one dash or two.
    static const QStringList withValue{"platform", "platformpluginpath", "platformtheme", "plugin",
                                       "qwindowgeometry", "geometry", "qwindowtitle", "title",
                                       "qwindowicon", "icon", "style", "stylesheet", "session",
                                       "display", "name", "qmljsdebugger"};
    static const QStringList switches{"reverse", "nograb", "dograb", "sync", "widgetcount", "testability"};
    *takesValue = false;
    if (argument.size() < 2 || !argument.startsWith(QLatin1Char('-')) || argument == QLatin1String("--"))
        return false;
    if (argument.startsWith(QLatin1String("-psn_")))
        return true; // a process number older macOS versions pass to programs started from Finder
    QString name = argument.mid(argument.startsWith(QLatin1String("--")) ? 2 : 1);
    if (name.size() > 2 && name.startsWith(QLatin1String("NS")) && name.at(2).isUpper()) {
        *takesValue = true; // a macOS setting such as -NSDocumentRevisionsDebugMode YES
        return true;
    }
    const qsizetype equals = name.indexOf(QLatin1Char('='));
    if (equals >= 0)
        return withValue.contains(name.left(equals));
    if (withValue.contains(name)) {
        *takesValue = true;
        return true;
    }
    return switches.contains(name);
}

QString helpText()
{
    QString text = QStringLiteral(
        "Usage: revelio [options] [file | folder | web address | -]...\n"
        "\n"
        "Open images, folders or web addresses. A single - reads an image from standard input.\n");
    for (const QString &group : {QStringLiteral("Viewing"), QStringLiteral("Browsing"),
                                 QStringLiteral("Startup"), QStringLiteral("Information")}) {
        text += QLatin1Char('\n') + group + QStringLiteral(":\n");
        for (const Option &option : options()) {
            if (option.group != group)
                continue;
            const QString &first = option.names.constFirst();
            QString left = first.size() == 1 ? QStringLiteral("-%1, ").arg(first) : QStringLiteral("    ");
            left += QStringLiteral("--") + option.names.constLast();
            if (!option.value.isEmpty())
                left += QStringLiteral(" <%1>").arg(option.value);
            const QStringList lines = option.help.split(QLatin1Char('\n'));
            text += QStringLiteral("  ") + left.leftJustified(26) + lines.constFirst() + QLatin1Char('\n');
            for (qsizetype i = 1; i < lines.size(); ++i)
                text += QString(28, QLatin1Char(' ')) + lines.at(i) + QLatin1Char('\n');
        }
    }
    text += QStringLiteral(
        "\n"
        "Options apply to this run only. Saved preferences do not change.\n"
        "Several folders open in tabs of their own.\n"
        "\n"
        "Examples:\n"
        "  revelio ~/Pictures                Browse a folder\n"
        "  revelio -r -t 3 ~/Pictures        Slideshow of a folder and its subfolders\n"
        "  revelio -z fit *.jpg              Only these files, fitted to the window\n"
        "  revelio ~/Pictures ~/Downloads    Each folder in its own tab\n"
        "  curl -s https://example.com/a.png | revelio -\n"
        "  revelio --list-formats | grep avif\n");
    return text;
}

Result parse(const QStringList &arguments, const QString &workingDirectory)
{
    Result result;
    auto fail = [&result](const QString &error, const QString &hint) {
        result.action = Action::Error;
        result.error = error;
        result.hint = hint;
        return result;
    };
    const QString tryHelp = QStringLiteral("Try \"revelio --help\" for the list of options.");

    // Qt's own options are QApplication's business.
    QStringList kept{arguments.value(0, QStringLiteral("revelio"))};
    bool literal = false;
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString &argument = arguments.at(i);
        bool takesValue = false;
        if (!literal && isQtOption(argument, &takesValue)) {
            if (takesValue)
                ++i;
            continue;
        }
        if (argument == QLatin1String("--"))
            literal = true;
        kept << argument;
    }

    QCommandLineParser parser;
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsCompactedShortOptions);
    for (const Option &option : options())
        parser.addOption(QCommandLineOption(option.names, option.help, option.value));
    if (!parser.parse(kept)) {
        // "-fullscreen" reads as the letters f, u, l...: say what was meant instead.
        for (qsizetype i = 1; i < kept.size(); ++i) {
            const QString &argument = kept.at(i);
            if (argument == QLatin1String("--"))
                break;
            if (argument.size() > 2 && argument.startsWith(QLatin1Char('-'))
                && !argument.startsWith(QLatin1String("--"))) {
                const QString name = argument.mid(1).section(QLatin1Char('='), 0, 0);
                if (longNames(false).contains(name))
                    return fail(QStringLiteral("unknown option %1.").arg(argument),
                                QStringLiteral("Long options take two dashes: --%1").arg(name));
            }
        }
        const QStringList unknown = parser.unknownOptionNames();
        if (!unknown.isEmpty()) {
            const QString &name = unknown.constFirst();
            const QString given = (name.size() == 1 ? QStringLiteral("-") : QStringLiteral("--")) + name;
            const QString near = closest(name, optionNames());
            return fail(QStringLiteral("unknown option %1.").arg(given),
                        near.isEmpty() ? tryHelp : QStringLiteral("Did you mean --%1?").arg(near));
        }
        QString text = parser.errorText();
        if (!text.isEmpty())
            text[0] = text.at(0).toLower();
        return fail(text, tryHelp);
    }

    if (parser.isSet(QStringLiteral("help")) || parser.isSet(QStringLiteral("help-all"))) {
        result.action = Action::Help;
        return result;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        result.action = Action::Version;
        return result;
    }
    if (parser.isSet(QStringLiteral("list-formats"))) {
        result.action = Action::ListFormats;
        return result;
    }

    Request &request = result.request;
    request.fullScreen = parser.isSet(QStringLiteral("fullscreen"));
    request.recursive = parser.isSet(QStringLiteral("recursive"));
    request.descending = parser.isSet(QStringLiteral("descending"));
    request.shuffle = parser.isSet(QStringLiteral("shuffle"));
    request.noPreload = parser.isSet(QStringLiteral("no-preload"));
    request.newWindow = parser.isSet(QStringLiteral("new-window"));
    request.portable = parser.isSet(QStringLiteral("portable"));
    request.gather = parser.isSet(QStringLiteral("gather"));

    if (parser.isSet(QStringLiteral("zoom"))) {
        const QString given = parser.value(QStringLiteral("zoom"));
        const QString value = given.trimmed().toLower();
        if (value == QLatin1String("fit") || value == QLatin1String("window")) {
            request.view = View::Fit;
        } else if (value == QLatin1String("width")) {
            request.view = View::FitWidth;
        } else if (value == QLatin1String("height")) {
            request.view = View::FitHeight;
        } else {
            QString number = value;
            if (number.endsWith(QLatin1Char('%')))
                number.chop(1);
            bool ok = false;
            const double percent = number.toDouble(&ok);
            if (!ok || !(percent >= kMinimumZoom && percent <= kMaximumZoom))
                return fail(QStringLiteral("invalid zoom \"%1\".").arg(given),
                            QStringLiteral("Use a percentage from 1 to 6400, or fit, width or height."));
            request.view = View::Zoom;
            request.zoomPercent = percent;
        }
    }
    if (parser.isSet(QStringLiteral("fit"))) {
        if (request.view != View::Saved && request.view != View::Fit)
            return fail(QStringLiteral("--fit and --zoom %1 cannot be used together.")
                            .arg(parser.value(QStringLiteral("zoom"))),
                        QStringLiteral("Use one of them."));
        request.view = View::Fit;
    }

    QString intervalOption;
    if (parser.isSet(QStringLiteral("interval")))
        intervalOption = QStringLiteral("interval");
    else if (parser.isSet(QStringLiteral("slideshow-interval")))
        intervalOption = QStringLiteral("slideshow-interval");
    if (!intervalOption.isEmpty()) {
        const QString given = parser.value(intervalOption);
        bool ok = false;
        const double seconds = given.trimmed().toDouble(&ok);
        if (!ok || !(seconds >= kMinimumInterval && seconds <= kMaximumInterval))
            return fail(QStringLiteral("invalid interval \"%1\".").arg(given),
                        QStringLiteral("Use a number of seconds from 0.2 to 3600, for example 3 or 0.5."));
        request.intervalMs = qRound(seconds * 1000.0);
    }
    // Choosing how a slideshow runs asks for one.
    request.slideshow = parser.isSet(QStringLiteral("slideshow")) || !intervalOption.isEmpty() || request.shuffle;

    if (parser.isSet(QStringLiteral("sort"))) {
        const QString given = parser.value(QStringLiteral("sort"));
        const QString value = given.trimmed().toLower();
        qsizetype index = sortFields().indexOf(value);
        if (value == QLatin1String("date"))
            index = sortFields().indexOf(QStringLiteral("modified"));
        else if (value == QLatin1String("taken"))
            index = sortFields().indexOf(QStringLiteral("captured"));
        if (index < 0) {
            const QString near = closest(value, sortFields());
            return fail(QStringLiteral("unknown sort field \"%1\".").arg(given)
                            + (near.isEmpty() ? QString() : QStringLiteral(" Did you mean \"%1\"?").arg(near)),
                        QStringLiteral("Valid fields: name, modified, created, captured, size, dimensions, type."));
        }
        request.sort = SortKey(index);
    }

    QStringList given = parser.values(QStringLiteral("folder"));
    given += parser.positionalArguments();
    const QDir base(workingDirectory);
    for (const QString &argument : std::as_const(given)) {
        if (argument.isEmpty())
            continue;
        if (argument == QLatin1String("-")) {
            request.standardInput = true;
            continue;
        }
        if (argument.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
            || argument.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
            if (!request.urls.contains(argument))
                request.urls << argument;
            continue;
        }
        QString path = argument;
        if (argument.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
            const QUrl url(argument);
            if (url.isLocalFile())
                path = url.toLocalFile();
        }
        path = QDir::cleanPath(base.absoluteFilePath(path));
        if (!request.paths.contains(path))
            request.paths << path;
    }
    if (request.urls.size() > 1) {
        result.warnings << QStringLiteral("one web address is opened at a time; left out: %1")
                               .arg(request.urls.mid(1).join(QStringLiteral(", ")));
        request.urls = request.urls.mid(0, 1);
    }
    return result;
}

QJsonObject Request::toJson() const
{
    QJsonObject object;
    object[QStringLiteral("paths")] = QJsonArray::fromStringList(paths);
    object[QStringLiteral("urls")] = QJsonArray::fromStringList(urls);
    object[QStringLiteral("fullScreen")] = fullScreen;
    object[QStringLiteral("slideshow")] = slideshow;
    object[QStringLiteral("intervalMs")] = intervalMs;
    object[QStringLiteral("shuffle")] = shuffle;
    object[QStringLiteral("view")] = int(view);
    object[QStringLiteral("zoomPercent")] = zoomPercent;
    if (sort)
        object[QStringLiteral("sort")] = int(*sort);
    object[QStringLiteral("descending")] = descending;
    object[QStringLiteral("recursive")] = recursive;
    object[QStringLiteral("noPreload")] = noPreload;
    return object;
}

std::optional<Request> Request::fromJson(const QJsonObject &object)
{
    if (!object.value(QStringLiteral("paths")).isArray())
        return std::nullopt;
    Request request;
    const QJsonArray paths = object.value(QStringLiteral("paths")).toArray();
    for (const QJsonValue &value : paths) {
        if (value.isString() && QDir::isAbsolutePath(value.toString()))
            request.paths << value.toString();
    }
    const QJsonArray urls = object.value(QStringLiteral("urls")).toArray();
    for (const QJsonValue &value : urls) {
        if (value.isString())
            request.urls << value.toString();
    }
    request.fullScreen = object.value(QStringLiteral("fullScreen")).toBool();
    request.slideshow = object.value(QStringLiteral("slideshow")).toBool();
    // 0 means the window's own interval; anything else is held to the limits of the command line.
    request.intervalMs = qBound(0, object.value(QStringLiteral("intervalMs")).toInt(),
                                int(kMaximumInterval * 1000));
    if (request.intervalMs > 0)
        request.intervalMs = qMax(request.intervalMs, int(kMinimumInterval * 1000));
    request.shuffle = object.value(QStringLiteral("shuffle")).toBool();
    const int view = object.value(QStringLiteral("view")).toInt();
    if (view < int(View::Saved) || view > int(View::Zoom))
        return std::nullopt;
    request.view = View(view);
    if (request.view == View::Zoom) {
        const double percent = object.value(QStringLiteral("zoomPercent")).toDouble();
        if (!(percent >= kMinimumZoom && percent <= kMaximumZoom))
            return std::nullopt;
        request.zoomPercent = percent;
    }
    if (object.contains(QStringLiteral("sort"))) {
        const int sort = object.value(QStringLiteral("sort")).toInt(-1);
        if (sort < 0 || sort >= sortFields().size())
            return std::nullopt;
        request.sort = SortKey(sort);
    }
    request.descending = object.value(QStringLiteral("descending")).toBool();
    request.recursive = object.value(QStringLiteral("recursive")).toBool();
    request.noPreload = object.value(QStringLiteral("noPreload")).toBool();
    return request;
}

} // namespace CommandLine
