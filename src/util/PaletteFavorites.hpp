// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QStringList>

namespace chatterino {

ExpectedStr<QStringList> loadPaletteFavorites(const QString &directory);
ExpectedStr<void> setPaletteFavorite(const QString &directory,
                                     const QString &id, bool pinned);
ExpectedStr<void> movePaletteFavorite(const QString &directory,
                                     const QString &id, int direction);

}  // namespace chatterino
