// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UsercardTwitchBadges.hpp"

#include "Test.hpp"

using namespace chatterino;

TEST(UsercardTwitchBadges, KeepsChannelRoleBadgesTogetherOnTheCard)
{
    const auto version = QStringLiteral("1");
    for (const auto &key :
         {QStringLiteral("vip"), QStringLiteral("moderator"),
          QStringLiteral("lead_moderator"), QStringLiteral("artist-badge")})
    {
        EXPECT_EQ(usercardTwitchBadgeFlag(TwitchBadge(key, version)),
                  MessageElementFlag::BadgeChannelAuthority);
    }
    // The card grouping leaves the chat badge classification intact.
    EXPECT_EQ(TwitchBadge(QStringLiteral("artist-badge"), version).flag_,
              MessageElementFlag::BadgeVanity);
    EXPECT_EQ(usercardTwitchBadgeFlag(
                  TwitchBadge(QStringLiteral("subscriber"), version)),
              MessageElementFlag::BadgeSubscription);
}

TEST(UsercardTwitchBadges, AcceptsOnlyTheMatchingTwitchChatter)
{
    Message message;
    message.platform = MessagePlatform::AnyOrTwitch;
    message.loginName = QStringLiteral("fixture");
    message.userID = QStringLiteral("123");

    EXPECT_TRUE(isTwitchUsercardBadgeSource(message, u"Fixture", {}));
    EXPECT_TRUE(isTwitchUsercardBadgeSource(message, u"new_login", u"123"));
    EXPECT_FALSE(isTwitchUsercardBadgeSource(message, u"fixture", u"456"));
    EXPECT_FALSE(isTwitchUsercardBadgeSource(message, u"mentioned_user", {}));
    message.userID.clear();
    EXPECT_FALSE(isTwitchUsercardBadgeSource(message, u"fixture", u"123"));
    message.userID = QStringLiteral("123");

    message.platform = MessagePlatform::YouTube;
    EXPECT_FALSE(isTwitchUsercardBadgeSource(message, u"fixture", u"123"));

    message.platform = MessagePlatform::AnyOrTwitch;
    message.flags.set(MessageFlag::Whisper);
    EXPECT_FALSE(isTwitchUsercardBadgeSource(message, u"fixture", u"123"));
}
