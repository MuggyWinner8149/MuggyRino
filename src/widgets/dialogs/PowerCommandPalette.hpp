// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/SavedMessages.hpp"

#include <optional>

class QWidget;

namespace chatterino {

class Split;
class Window;

void showPowerCommandPalette(Window *window,
                             std::optional<SavedMessage> message = {},
                             Split *contextSplit = nullptr,
                             QWidget *dialogParent = nullptr);
QString runPowerCommandHotkey(Window *window, const QString &id);

}  // namespace chatterino
