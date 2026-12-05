// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

// The interface icons: outline drawings in the resources (icons/ui), painted in the
// given color so that they follow the light or dark theme.
namespace Icons {

QIcon get(const QString &name, const QColor &color);

} // namespace Icons
