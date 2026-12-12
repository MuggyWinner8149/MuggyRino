// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/api/TwitchGql.hpp"
#include "Test.hpp"

#include <QJsonDocument>

using namespace chatterino;

namespace {

GqlUsercardHistoryResult parseHistory(const QByteArray &body,
                                    std::optional<int> status = 200)
{
    const auto json = QJsonDocument::fromJson(body);
    return TwitchGql::parseUsercardMessageHistory(
        QJsonValue::fromVariant(json.toVariant()), status);
}

}  // namespace

TEST(UsercardMessageHistoryTest, ReadsBatchedPagesAndPrefersPageCursor)
{
    const auto result = parseHistory(R"([
        {"data":{"viewerCardModLogs":{"messages":{
            "pageInfo":{"hasNextPage":true,"endCursor":"next"},
            "edges":[{"cursor":"edge","node":{
                "id":"one","content":{"text":"Example message"},
                "sentAt":"2026-12-11T00:00:00Z","isDeleted":true,
                "sender":{"id":"100","login":"example",
                          "displayBadges":[{"setID":"moderator","version":"1"}]}
            }}]
        }}}}
    ])");
    const auto *page = std::get_if<GqlUsercardMessagePage>(&result);
    ASSERT_NE(page, nullptr);
    EXPECT_TRUE(page->hasNextPage);
    EXPECT_EQ(page->nextCursor, "next");
    ASSERT_EQ(page->messages.size(), 1);
    EXPECT_EQ(page->messages.front().id, "one");
    EXPECT_EQ(page->messages.front().senderId, "100");
    EXPECT_EQ(page->messages.front().senderBadges, "moderator/1");
    EXPECT_TRUE(page->messages.front().isDeleted);
}

TEST(UsercardMessageHistoryTest, DistinguishesExhaustionFromInvalidPages)
{
    const auto exhausted = parseHistory(R"({"data":{"viewerCardModLogs":{
        "messages":{"edges":[],"pageInfo":{"hasNextPage":false}}
    }}})");
    const auto *page = std::get_if<GqlUsercardMessagePage>(&exhausted);
    ASSERT_NE(page, nullptr);
    EXPECT_FALSE(page->hasNextPage);
    EXPECT_TRUE(page->messages.empty());

    const auto missingCursor = parseHistory(R"({"data":{"viewerCardModLogs":{
        "messages":{"edges":[],"pageInfo":{"hasNextPage":true}}
    }}})");
    EXPECT_EQ(std::get<GqlUsercardHistoryError>(missingCursor),
              GqlUsercardHistoryError::Unavailable);
    EXPECT_EQ(std::get<GqlUsercardHistoryError>(parseHistory(R"({"data":{}})")),
              GqlUsercardHistoryError::Unavailable);
}

TEST(UsercardMessageHistoryTest, SeparatesLoginPermissionAndRetryFailures)
{
    using Error = GqlUsercardHistoryError;
    EXPECT_EQ(std::get<Error>(parseHistory({}, 401)),
              Error::AuthenticationRequired);
    EXPECT_EQ(std::get<Error>(parseHistory({}, 403)), Error::PermissionDenied);
    EXPECT_EQ(std::get<Error>(parseHistory({}, 429)), Error::RateLimited);
    EXPECT_EQ(std::get<Error>(parseHistory({}, 503)), Error::RequestFailed);
    EXPECT_EQ(std::get<Error>(parseHistory({}, {})), Error::RequestFailed);
    EXPECT_EQ(std::get<Error>(parseHistory(R"({"errors":[
        {"message":"PersistedQueryNotFound"}
    ]})")), Error::Unavailable);
    EXPECT_EQ(std::get<Error>(parseHistory(R"({"errors":[
        {"message":"Missing OAuth token"}
    ]})")), Error::AuthenticationRequired);
    EXPECT_EQ(std::get<Error>(parseHistory(
                  R"({"data":{"viewerCardModLogs":null}})")),
              Error::PermissionDenied);
}
