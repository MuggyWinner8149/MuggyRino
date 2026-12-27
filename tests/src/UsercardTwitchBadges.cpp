// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UsercardTwitchBadges.hpp"

#include "messages/Emote.hpp"
#include "providers/community/CommunityBadges.hpp"
#include "Test.hpp"

#include <QJsonDocument>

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

TEST(CommunityBadges, DisplaysOnlyEquippedStreamNookBadgesWithTheirSource)
{
    const auto catalog = QJsonDocument::fromJson(R"({
      "badges": [
        {"version": "a", "name": "Test <Badge>", "description": "Supporter",
         "image_url": "https://streamnook.app/cosmetics/a.png",
         "active_userids": ["123", "invalid-id"], "userids": ["123", "456"]},
        {"version": "b", "name": "Wrong artwork source",
         "image_url": "https://example.com/b.png", "active_userids": ["789"]}
      ]
    })").object();
    const auto badges = chatbadges::parseStreamNook(catalog);
    ASSERT_TRUE(badges);
    ASSERT_EQ(badges->size(), 1);
    ASSERT_TRUE(badges->contains("123"));

    BadgeElement badge(badges->value("123"), MessageElementFlag::BadgeStreamNook);
    const auto tooltip = chatbadges::tooltip(
        badge, badge.getTooltip(), {}, MessagePlatform::AnyOrTwitch);
    EXPECT_TRUE(tooltip.contains("Test &lt;Badge&gt;"));
    EXPECT_TRUE(tooltip.contains("Supporter"));
    EXPECT_TRUE(tooltip.contains("From StreamNook"));
}

TEST(CommunityBadges, ReadsTheFirstLimerinoBadgeAsEquipped)
{
    const auto catalog = QJsonDocument::fromJson(R"({
      "badges": [
        {"id": "first", "kind": "BADGE",
         "data": {"tooltip": "Equipped badge", "about": "Badge description",
                  "host": {"url": "//api.limerino.com/v1/badges/art/first/1",
                           "files": [{"name": "1x.webp", "static_name": "1x.png"}]}}},
        {"id": "second", "kind": "BADGE",
         "data": {"tooltip": "Owned badge",
                  "host": {"url": "//api.limerino.com/v1/badges/art/second/1",
                           "files": [{"name": "1x.png"}]}}},
        {"id": "external", "kind": "BADGE",
         "data": {"tooltip": "Unrelated artwork",
                  "host": {"url": "//example.com/v1/badges/art/external/1",
                           "files": [{"name": "1x.png"}]}}}
      ],
      "users": {"123": ["first", "second"], "456": [],
                "789": ["external", "second"], "bad-id": ["first"]}
    })").object();
    const auto badges = chatbadges::parseLimerino(catalog);
    ASSERT_TRUE(badges);
    ASSERT_EQ(badges->size(), 1);
    ASSERT_TRUE(badges->contains("123"));
    EXPECT_EQ(badges->value("123")->name.string, "limerino:first");

    BadgeElement badge(badges->value("123"), MessageElementFlag::BadgeLimerino);
    const auto tooltip = chatbadges::tooltip(
        badge, badge.getTooltip(), {}, MessagePlatform::AnyOrTwitch);
    EXPECT_TRUE(tooltip.contains("Equipped badge"));
    EXPECT_TRUE(tooltip.contains("Badge description"));
    EXPECT_TRUE(tooltip.contains("From Limerino"));
}

TEST(CommunityBadges, ResolvesMuggyRinoLogosForExactPublishedAccountIds)
{
    const auto catalog = QJsonDocument::fromJson(R"({
      "version": 1,
      "badges": [
        {"id": "first", "name": "MuggyRino <supporter>",
         "description": "Project contributor", "active_userids": ["123"]}
      ]
    })").object();
    const auto badges = chatbadges::parseMuggyRino(catalog);
    ASSERT_TRUE(badges);
    ASSERT_EQ(badges->size(), 1);
    ASSERT_TRUE(badges->contains("123"));
    EXPECT_FALSE(badges->value("124"));
    BadgeElement badge(badges->value("123"), MessageElementFlag::BadgeMuggyRino);
    const auto tooltip = chatbadges::tooltip(
        badge, badge.getTooltip(), {}, MessagePlatform::AnyOrTwitch);
    EXPECT_TRUE(tooltip.contains("MuggyRino &lt;supporter&gt;"));
    EXPECT_TRUE(tooltip.contains("linked to this account"));
    EXPECT_TRUE(tooltip.contains("From MuggyRino"));

    const auto invalid = QJsonDocument::fromJson(R"({
      "version": 1,
      "badges": [{"id":"first","name":"Test","active_userids":["123","123"]}]
    })").object();
    EXPECT_FALSE(chatbadges::parseMuggyRino(invalid));
}
