// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

class QWidget;

namespace chatterino {

class Window;

void showMuggyRinoInstallHelp(QWidget *parent);
void showMuggyRinoWhatsNew(Window *window);
void maybeShowMuggyRinoWhatsNew(Window *window, bool newProfile);

}  // namespace chatterino
