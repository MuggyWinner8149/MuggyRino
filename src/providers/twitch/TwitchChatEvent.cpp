// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "providers/twitch/TwitchChatEvent.hpp"

namespace chatterino {

std::shared_ptr<const TwitchChatEvent> TwitchChatEvent::make(
    TwitchChatEventKind kind, QString ownerId, QString title, QString viewer,
    QString text, const QString &actionId)
{
    QString caption;
    switch (kind)
    {
        case TwitchChatEventKind::Held:
            caption = QStringLiteral("[Held for review]");
            break;
        case TwitchChatEventKind::Approved:
            caption = QStringLiteral("[Approved]");
            break;
        case TwitchChatEventKind::Declined:
            caption = QStringLiteral("[Declined]");
            break;
        case TwitchChatEventKind::PowerUp:
            caption = QStringLiteral("Power-up · %1 · %2").arg(title, viewer);
            break;
        case TwitchChatEventKind::HandledPowerUp:
            caption = QStringLiteral("Handled · %1 · %2").arg(title, viewer);
            break;
    }

    auto header = std::make_unique<TextElement>(
        std::move(caption), MessageElementFlag::Text, MessageColor::System,
        FontStyle::ChatMediumBold);
    if (!actionId.isEmpty())
    {
        header->setLink({Link::OpenCustomPowerUpCard, actionId});
    }
    std::unique_ptr<TextElement> body;
    if (!text.isEmpty())
    {
        body = std::make_unique<TextElement>(text, MessageElementFlag::Text);
    }
    return std::make_shared<const TwitchChatEvent>(TwitchChatEvent{
        kind,
        std::move(ownerId),
        std::move(title),
        std::move(viewer),
        std::move(text),
        std::move(header),
        std::move(body),
    });
}

}  // namespace chatterino
