// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "providers/twitch/TwitchNameHistory.hpp"

#include "Test.hpp"

#include <QJsonArray>
#include <QJsonObject>

using namespace chatterino;
using namespace Qt::Literals;

namespace {

QJsonObject observation(const QString &login, const QString &firstTimestamp,
                        const QString &lastTimestamp)
{
    return {{"user_login"_L1, login},
            {"first_timestamp"_L1, firstTimestamp},
            {"last_timestamp"_L1, lastTimestamp}};
}

}  // namespace

TEST(TwitchNameHistory, UsesVerifiedCurrentLoginAndRecordedDates)
{
    const auto result = detail::parseTwitchNameHistoryResponse(
        QJsonArray{
            observation(u"Previous"_s, u"2025-06-05T12:00:00Z"_s,
                        u"2025-06-10T12:00:00Z"_s),
            observation(u"older"_s, u"2024-06-05T12:00:00Z"_s,
                        u"2024-06-10T12:00:00Z"_s),
            observation(u"previous"_s, u"2023-06-05T12:00:00Z"_s,
                        u"2023-06-10T12:00:00Z"_s),
            observation(u"stillcurrent"_s, u"2022-06-05T12:00:00Z"_s,
                        u"2022-06-10T12:00:00Z"_s),
        },
        u"123456"_s, u"StillCurrent"_s);

    ASSERT_TRUE(result);
    EXPECT_EQ(result->userId, u"123456"_s);
    EXPECT_EQ(result->currentLogin, u"stillcurrent"_s);
    ASSERT_EQ(result->entries.size(), 3);
    EXPECT_EQ(result->entries[0].login, u"previous"_s);
    EXPECT_TRUE(result->entries[0].rightText.endsWith(u"2025"_s));
    EXPECT_EQ(result->entries[1].login, u"older"_s);
    EXPECT_EQ(result->entries[2].login, u"stillcurrent"_s);
    EXPECT_NE(result->entries[2].rightText, u"Present"_s);
}

TEST(TwitchNameHistory, TreatsUnknownDateAsUnknownAndSkipsBadNames)
{
    const auto result = detail::parseTwitchNameHistoryResponse(
        QJsonArray{
            observation(u"<a href='x'>"_s, {}, {}),
            observation(u"unknown_date"_s, u"bad date"_s, {}),
            observation(u"dated"_s, u"2025-06-05T12:00:00Z"_s,
                        u"2025-06-10T12:00:00Z"_s),
        },
        u"123456"_s, u"current"_s);

    ASSERT_TRUE(result);
    ASSERT_EQ(result->entries.size(), 2);
    EXPECT_EQ(result->entries[0].login, u"dated"_s);
    EXPECT_EQ(result->entries[1].login, u"unknown_date"_s);
    EXPECT_EQ(result->entries[1].leftText, u"Unknown"_s);
    EXPECT_EQ(result->entries[1].rightText, u"Unknown"_s);
}

TEST(TwitchNameHistory, SeparatesEmptyObservationsFromMalformedResponses)
{
    const auto empty = detail::parseTwitchNameHistoryResponse(
        QJsonArray{}, u"123456"_s, u"current"_s);
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->entries.empty());
    EXPECT_EQ(empty->currentLogin, u"current"_s);

    EXPECT_FALSE(detail::parseTwitchNameHistoryResponse(
        QJsonObject{}, u"123456"_s, u"current"_s));
    EXPECT_FALSE(detail::parseTwitchNameHistoryResponse(
        QJsonArray{observation(u"invalid login"_s, {}, {})}, u"123456"_s,
        u"current"_s));
    EXPECT_FALSE(detail::parseTwitchNameHistoryResponse(
        QJsonArray{}, u"123456?other=1"_s, u"current"_s));
}

TEST(TwitchNameHistory, CapsTheDisplayedEntries)
{
    QJsonArray observations;
    for (int i = 0; i < TWITCH_NAME_HISTORY_LIMIT + 3; ++i)
    {
        observations.append(observation(u"user%1"_s.arg(i), {}, {}));
    }
    const auto result = detail::parseTwitchNameHistoryResponse(
        observations, u"123456"_s, u"current"_s);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->entries.size(), TWITCH_NAME_HISTORY_LIMIT);
}
