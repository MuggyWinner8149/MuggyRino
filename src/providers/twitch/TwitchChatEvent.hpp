// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/MessageElement.hpp"

#include <memory>

namespace chatterino {

enum class TwitchChatEventKind {
    Held,
    Approved,
    Declined,
    PowerUp,
    HandledPowerUp
};

struct TwitchChatEvent {
    TwitchChatEventKind kind;
    QString ownerId;
    QString title;
    QString viewer;
    QString text;
    std::unique_ptr<MessageElement> header;
    std::unique_ptr<MessageElement> body;

    static std::shared_ptr<const TwitchChatEvent> make(
        TwitchChatEventKind kind, QString ownerId, QString title = {},
        QString viewer = {}, QString text = {}, const QString &actionId = {});
};

}  // namespace chatterino
