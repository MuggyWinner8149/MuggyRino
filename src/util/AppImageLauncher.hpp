// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QString>

namespace chatterino::appimage {

enum class LauncherResult { Added, AlreadyAdded, Conflict, Failed };
enum class LauncherStatus { Missing, Current, Moved, AnotherLauncher, Unavailable };

QString runningImage();
LauncherResult addLauncher(const QString &image, const QString &dataDirectory,
                           const QByteArray &icon);
LauncherStatus launcherStatus(const QString &image, const QString &dataDirectory);
LauncherResult repairLauncher(const QString &image, const QString &dataDirectory);

}  // namespace chatterino::appimage
