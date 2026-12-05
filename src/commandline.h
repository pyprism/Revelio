// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include "playlist.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <optional>

// What was asked for on the command line, kept apart from carrying it out: it is checked
// before any window exists, and it can be handed to a window that is already running.
namespace CommandLine {

enum class View { Saved, Fit, FitWidth, FitHeight, Zoom };

struct Request
{
    QStringList paths;          // absolute files and folders, in the order given
    QStringList urls;           // http and https addresses
    bool standardInput = false; // "-": an image on standard input
    QString standardInputFile;  // where it was stored; never handed to another instance
    bool fullScreen = false;
    bool slideshow = false;
    int intervalMs = 0; // 0: the saved interval
    bool shuffle = false;
    View view = View::Saved;
    double zoomPercent = 0.0; // with View::Zoom
    std::optional<SortKey> sort;
    bool descending = false;
    bool recursive = false;
    bool noPreload = false;
    bool newWindow = false;
    bool portable = false;
    // Started by a file manager for one of several selected files: those started
    // together are opened together. Never handed to another instance as such.
    bool gather = false;

    // For a running window: everything except what only this process can use.
    QJsonObject toJson() const;
    static std::optional<Request> fromJson(const QJsonObject &object);
};

enum class Action { Run, Help, Version, ListFormats, Error };

struct Result
{
    Action action = Action::Run;
    Request request;
    QString error;        // with Action::Error: one sentence, without the program name
    QString hint;         // a second line that helps to correct it, or empty
    QStringList warnings; // parts of the command line that will not be used
};

// The arguments as the program received them, the program itself first. Qt's own
// options (-style, -platform and the like) are left to QApplication.
Result parse(const QStringList &arguments, const QString &workingDirectory);
QString helpText();
// The long option names shown in the help, without dashes.
QStringList optionNames();
bool isQtOption(const QString &argument, bool *takesValue);

constexpr double kMinimumZoom = 1.0;      // percent, as the view allows
constexpr double kMaximumZoom = 6400.0;
constexpr double kMinimumInterval = 0.2;  // seconds
constexpr double kMaximumInterval = 3600.0;

} // namespace CommandLine
