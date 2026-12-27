// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <memory>

namespace chatterino {

class Split;
struct Message;

void showChatMessageStyleEditor(Split &split,
                                std::shared_ptr<const Message> sample = {},
                                const QString &sourceName = {});

}  // namespace chatterino
