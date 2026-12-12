// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

class QWidget;

namespace chatterino {

class Split;

void showChatterLabels(QWidget *parent, const QString &directory,
                       const QString &platform = {}, const QString &author = {},
                       bool respectStreamerMode = false);
void showActionAvailability(Split *split);

}  // namespace chatterino
