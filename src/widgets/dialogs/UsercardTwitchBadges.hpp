// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Message.hpp"
#include "providers/twitch/TwitchBadge.hpp"

namespace chatterino {

inline MessageElementFlag usercardTwitchBadgeFlag(const TwitchBadge &badge)
{
    // Artist is a channel role. Keep chat's existing vanity slot and use the
    // channel roles preference when rendering it on a profile card.
    return badge.key_ == u"artist-badge"
               ? MessageElementFlag::BadgeChannelAuthority
               : badge.flag_;
}

inline bool isTwitchUsercardBadgeSource(const Message &message,
                                        QStringView login, QStringView userId)
{
    if (message.platform != MessagePlatform::AnyOrTwitch ||
        message.flags.hasAny({MessageFlag::System, MessageFlag::Timeout,
                              MessageFlag::Subscription, MessageFlag::Whisper,
                              MessageFlag::ModerationAction,
                              MessageFlag::ClearChat}))
    {
        return false;
    }
    if (!userId.isEmpty())
    {
        return message.userID == userId;
    }
    return !login.isEmpty() && !message.loginName.isEmpty() &&
           login.compare(message.loginName, Qt::CaseInsensitive) == 0;
}

}  // namespace chatterino
