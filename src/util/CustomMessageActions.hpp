// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QString>

class QMenu;
class QWidget;

namespace chatterino {

struct SavedMessage;

ExpectedStr<QString> formatMessageActionTemplate(const QString &format,
                                                  const SavedMessage &message,
                                                  bool privateNote);

void addCustomMessageActions(QMenu &menu, QWidget *parent,
                             const SavedMessage &message,
                             const QString &profileDirectory);
void showCustomMessageActionsEditor(QWidget *parent,
                                    const QString &profileDirectory);

}  // namespace chatterino
