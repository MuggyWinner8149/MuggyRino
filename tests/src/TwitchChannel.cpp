// SPDX-FileCopyrightText: 2025 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/TwitchChannel.hpp"

#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/builtin/twitch/ModVipActions.hpp"
#include "controllers/highlights/HighlightController.hpp"
#include "messages/Message.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/Helix.hpp"
#include "mocks/Logging.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "providers/recentmessages/Api.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/ChannelPointReward.hpp"
#include "providers/twitch/PubSubManager.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "Test.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <vector>

namespace chatterino::detail {

TEST(TwitchChannelDetail_isUnknownCommand, good)
{
    // clang-format off
    std::vector<QString> cases{
        "/me hello",
        ".me hello",
        "/ hello",
        ". hello",
        "/ /hello",
        ". .hello",
        "/ .hello",
        ". /hello",
        ".", // this results in an empty message but not in an error (twitchdev/issues#1019)
        "/me",
        ".me",
        "..",
        "...",
        "....",
        "",
        "foo",
        "a",
        "!",
        ". .",
        ". ..",
        ".. ..",
        ".. .",
        "/ /",
        "/ .",
        ". /",
        ". ./",
        ".. /",
        ".. me",
        ". me",
    };
    // clang-format on

    for (const auto &input : cases)
    {
        ASSERT_FALSE(isUnknownCommand(input))
            << input << " should not be considered an unknown command";
    }
}

TEST(TwitchChannelDetail_isUnknownCommand, bad)
{
    // clang-format off
    std::vector<QString> cases{
        "/badcommand",
        ".badcommand",
        "/badcommand hello",
        ".badcommand hello",
        "/@badcommand hello",
        ".@badcommand hello",
        "/bann username ban reason",
        "/bann username",
        "//",
        "./",
        "./me",
        "./w",
        "/.",
        "/.me",
        "/.w",
        "/,me",
    };
    // clang-format on

    for (const auto &input : cases)
    {
        ASSERT_TRUE(isUnknownCommand(input))
            << input << " should be considered an unknown command";
    }
}

}  // namespace chatterino::detail

namespace chatterino {

class TwitchChannelTestAccess
{
public:
    static void setRoomId(TwitchChannel &channel, const QString &roomId)
    {
        channel.setRoomId(roomId);
    }

    static void completeHistory(
        TwitchChannel &channel, std::chrono::system_clock::time_point from,
        std::chrono::system_clock::time_point to,
        const recentmessages::LoadResult *result)
    {
        channel.activeHistoryRequest_ =
            TwitchChannel::HistoryRequest{from, to, false, 20};
        channel.updateChatService(channel.chatStatus_.history,
                                  TwitchChannel::ChatService::Loading);
        channel.finishRecentMessages(result);
    }

    static void checkQueuedRecovery(TwitchChannel &channel)
    {
        using namespace std::chrono_literals;
        const auto start = std::chrono::system_clock::now();
        channel.activeHistoryRequest_.emplace();
        channel.loadRecentMessagesReconnect(start, start + 3s);
        channel.loadRecentMessagesReconnect(start + 5s, start + 9s);

        ASSERT_TRUE(channel.pendingHistoryRecovery_);
        EXPECT_EQ(channel.pendingHistoryRecovery_->after, start);
        EXPECT_EQ(channel.pendingHistoryRecovery_->before, start + 9s);
        EXPECT_FALSE(channel.activeHistoryRequest_->after);
    }

    static void requestChannelBadges(TwitchChannel &channel)
    {
        channel.refreshBadges();
    }
};

namespace {

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : highlights(this->settings, &this->accounts)
        , pubSub("wss://127.0.0.1:9050")
    {
    }

    ILogging *getChatLogger() override
    {
        return &this->logging;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    HighlightController *getHighlights() override
    {
        return &this->highlights;
    }

    PubSub *getTwitchPubSub() override
    {
        return &this->pubSub;
    }

    mock::EmptyLogging logging;
    mock::MockTwitchIrcServer twitch;
    AccountController accounts;
    HighlightController highlights;
    PubSub pubSub;
};

TEST(TwitchChannel, UsercardRoleActionsRejectAnUnselectedActingAccount)
{
    MockApplication app;
    auto channel = std::make_shared<TwitchChannel>(QStringLiteral("fixture_owner"));
    TwitchChannelTestAccess::setRoomId(*channel, QStringLiteral("1234"));

    using commands::ModVipAction;
    const auto actions = {ModVipAction::AddModerator, ModVipAction::AddVIP,
                          ModVipAction::AddLeadModerator, ModVipAction::AddEditor};
    for (const auto action : actions)
    {
        bool succeeded = false;
        QString failure;
        commands::runUsercardRoleAction(
            channel, action, QStringLiteral("fixture_guest"), QStringLiteral("5678"),
            QStringLiteral("1234"), QStringLiteral("1234"),
            [&] { succeeded = true; },
            [&](const QString &error) { failure = error; });
        EXPECT_FALSE(succeeded);
        EXPECT_TRUE(failure.contains(QStringLiteral("selected Twitch account")));
    }
}

TEST(TwitchChannel, RoleStatusRejectsUnselectedAccount)
{
    MockApplication app;
    auto channel = std::make_shared<TwitchChannel>(QStringLiteral("fixture_owner"));
    TwitchChannelTestAccess::setRoomId(*channel, QStringLiteral("1234"));

    std::optional<commands::UsercardRoleStatus> status;
    commands::loadUsercardRoleStatus(
        channel, QStringLiteral("5678"), QStringLiteral("1234"),
        QStringLiteral("1234"), [&](auto result) { status = result; });
    ASSERT_TRUE(status.has_value());
    EXPECT_FALSE(status->moderator.has_value());
    EXPECT_FALSE(status->vip.has_value());
    EXPECT_FALSE(status->leadModerator.has_value());
}

TEST(TwitchChannel, RoleStatusRequiresAnExactFilteredResponse)
{
    static const auto target = QStringLiteral("5678");
    const QJsonObject matchingUser{{"user_id", target}};
    const QJsonObject differentUser{{"user_id", "5679"}};
    using detail::parseHelixChannelRoleAssignment;

    EXPECT_EQ(parseHelixChannelRoleAssignment(
                  QJsonObject{{"data", QJsonArray{matchingUser}}}, target),
              true);
    EXPECT_EQ(parseHelixChannelRoleAssignment(
                  QJsonObject{{"data", QJsonArray{}}}, target),
              false);
    EXPECT_EQ(parseHelixChannelRoleAssignment(QJsonObject{}, target),
              std::nullopt);
    EXPECT_EQ(parseHelixChannelRoleAssignment(
                  QJsonObject{{"data", QJsonArray{differentUser}}}, target),
              std::nullopt);
    EXPECT_EQ(parseHelixChannelRoleAssignment(
                  QJsonObject{{"data", QJsonArray{matchingUser, differentUser}}},
                  target),
              std::nullopt);
    EXPECT_EQ(parseHelixChannelRoleAssignment(
                  QJsonObject{{"data", QJsonArray{}},
                              {"pagination", QJsonObject{{"cursor", "next"}}}},
                  target),
              std::nullopt);
}

QJsonObject makeChannelPointRedemption(QString redemptionId,
                                       QString cursor = "cursor-1")
{
    QJsonObject redemption{
        {"channel_id", "11148817"},
        {"cursor", cursor},
        {"redeemed_at", "2026-05-28T12:00:00Z"},
        {"user",
         QJsonObject{
             {"id", "129546453"},
             {"login", "nerixyz"},
             {"display_name", "nerixyz"},
         }},
        {"reward",
         QJsonObject{
             {"channel_id", "11148817"},
             {"cost", 1},
             {"id", "31a2344e-0fce-4229-9453-fb2e8b6dd02c"},
             {"is_user_input_required", false},
             {"title", "my reward"},
         }},
    };

    if (!redemptionId.isEmpty())
    {
        redemption.insert("id", redemptionId);
    }

    return redemption;
}

QJsonObject makePinnedChatUnpinPayload(const QString &pinId)
{
    return QJsonObject{
        {"type", "unpin-message"},
        {"data",
         QJsonObject{
             {"id", pinId},
             {"unpinned_by",
              QJsonObject{
                  {"display_name", "Moderator"},
                  {"login", "moderator"},
              }},
         }},
    };
}

TEST(TwitchChannel, ChannelPointsDefaultToUnknown)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    EXPECT_EQ(channel.channelPointBalance(), -1);
}

TEST(TwitchChannel, ChannelPointsSignalOnlyOnBalanceChange)
{
    MockApplication app;
    TwitchChannel channel("pajlada");
    int signalCount = 0;
    auto connection = channel.channelPointsChanged.connect([&signalCount] {
        signalCount++;
    });

    channel.setChannelPointBalance(100);
    EXPECT_EQ(channel.channelPointBalance(), 100);
    EXPECT_EQ(signalCount, 1);

    channel.setChannelPointBalance(100);
    EXPECT_EQ(channel.channelPointBalance(), 100);
    EXPECT_EQ(signalCount, 1);

    channel.setChannelPointBalance(125);
    EXPECT_EQ(channel.channelPointBalance(), 125);
    EXPECT_EQ(signalCount, 2);
}

TEST(TwitchChannel, DuplicateChannelPointRewardPubSubMessageIgnored)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    const auto redemption =
        makeChannelPointRedemption("fd8af65d-3532-4e91-b30e-3995cefe576b");

    channel.addChannelPointReward(ChannelPointReward(redemption));
    channel.addChannelPointReward(ChannelPointReward(redemption));

    EXPECT_EQ(channel.countMessages(), 1);
}

TEST(TwitchChannel, DuplicateChannelPointRewardPubSubMessageIgnoredWithoutId)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    const auto redemption = makeChannelPointRedemption({}, "cursor-1");

    channel.addChannelPointReward(ChannelPointReward(redemption));
    channel.addChannelPointReward(ChannelPointReward(redemption));

    EXPECT_EQ(channel.countMessages(), 1);
}

TEST(TwitchChannel, ChannelPointsPubSubUpdateRequiresMatchingChannel)
{
    MockApplication app;
    TwitchChannel channel("pajlada");
    TwitchChannelTestAccess::setRoomId(channel, "111");
    channel.setChannelPointBalance(100);

    channel.handleUserPointsUpdate(QJsonObject{
        {"type", "points-spent"},
        {"data",
         QJsonObject{{"balance",
                      QJsonObject{{"channel_id", "222"}, {"balance", 90}}}}},
    });

    EXPECT_EQ(channel.channelPointBalance(), 100);
}

TEST(TwitchChannel, ChannelPointsPubSubUpdateIgnoresMalformedPayload)
{
    MockApplication app;
    TwitchChannel channel("pajlada");
    TwitchChannelTestAccess::setRoomId(channel, "111");
    channel.setChannelPointBalance(100);

    channel.handleUserPointsUpdate(QJsonObject{
        {"type", "points-spent"},
        {"data", QJsonObject{{"channel_id", "111"}}},
    });

    EXPECT_EQ(channel.channelPointBalance(), 100);
}

TEST(TwitchChannel, ChannelPointsPubSubUpdateAppliesMatchingBalance)
{
    MockApplication app;
    TwitchChannel channel("pajlada");
    TwitchChannelTestAccess::setRoomId(channel, "111");
    channel.setChannelPointBalance(100);

    channel.handleUserPointsUpdate(QJsonObject{
        {"type", "points-spent"},
        {"data",
         QJsonObject{{"balance",
                      QJsonObject{{"channel_id", "111"}, {"balance", 90}}}}},
    });

    EXPECT_EQ(channel.channelPointBalance(), 90);
}

TEST(TwitchChannel, PredictionPubSubUpdateSetsActivePrediction)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    int signalCount = 0;
    auto connection = channel.predictionChanged.connect([&signalCount] {
        signalCount++;
    });

    channel.handlePredictionUpdate(QJsonObject{
        {"type", "event-created"},
        {"data",
         QJsonObject{
             {"event",
              QJsonObject{
                  {"id", "prediction-1"},
                  {"title", "Will it work?"},
                  {"status", "ACTIVE"},
                  {"prediction_window_seconds", 120},
                  {"created_at", "2026-03-08T12:00:00Z"},
                  {"created_by",
                   QJsonObject{{"display_name", "Moderator"}}},
                  {"locked_by", QJsonObject{}},
                  {"ended_by", QJsonObject{}},
                  {"outcomes",
                   QJsonArray{
                       QJsonObject{{"id", "outcome-1"},
                                   {"title", "Yes"},
                                   {"total_points", 400},
                                   {"total_users", 4}},
                       QJsonObject{{"id", "outcome-2"},
                                   {"title", "No"},
                                   {"total_points", 100},
                                   {"total_users", 1}},
                   }},
              }},
         }},
    });

    auto prediction = *channel.accessPrediction();
    ASSERT_TRUE(prediction.has_value());
    EXPECT_EQ(prediction->id, "prediction-1");
    EXPECT_EQ(prediction->title, "Will it work?");
    EXPECT_EQ(prediction->status, "ACTIVE");
    ASSERT_EQ(prediction->outcomes.size(), 2);
    EXPECT_EQ(prediction->outcomes[0].title, "Yes");
    EXPECT_EQ(prediction->outcomes[1].title, "No");
    EXPECT_EQ(signalCount, 1);
}

TEST(TwitchChannel, PredictionCanceledClearsActivePrediction)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    TwitchChannel::PredictionEvent prediction;
    prediction.id = "prediction-1";
    prediction.title = "Will it work?";
    prediction.status = "ACTIVE";
    channel.setActivePrediction(prediction);

    channel.handlePredictionUpdate(QJsonObject{
        {"type", "event-canceled"},
        {"data", QJsonObject{}},
    });

    EXPECT_FALSE((*channel.accessPrediction()).has_value());
}

TEST(TwitchChannel, DuplicatePinnedChatUnpinOnlyAddsOneSystemMessage)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    TwitchChannel::PinnedMessage pin;
    pin.pinId = "pin-1";
    channel.setPinnedMessage(pin);

    int signalCount = 0;
    auto connection = channel.pinnedMessageChanged.connect([&signalCount] {
        signalCount++;
    });

    const auto messageCountBefore = channel.getMessageSnapshot().size();
    const auto payload = makePinnedChatUnpinPayload("pin-1");

    channel.handlePinnedChatUpdate(payload);
    channel.handlePinnedChatUpdate(payload);

    const auto messages = channel.getMessageSnapshot();
    ASSERT_EQ(messages.size(), messageCountBefore + 1);
    EXPECT_EQ(messages.back()->messageText, "Moderator unpinned the message.");
    EXPECT_FALSE((*channel.accessPinnedMessage()).has_value());
    EXPECT_EQ(signalCount, 1);
}

TEST(TwitchChannel, StalePinnedChatUnpinDoesNotClearNewerPin)
{
    MockApplication app;
    TwitchChannel channel("pajlada");

    TwitchChannel::PinnedMessage pin;
    pin.pinId = "pin-new";
    channel.setPinnedMessage(pin);

    const auto messageCountBefore = channel.getMessageSnapshot().size();

    channel.handlePinnedChatUpdate(makePinnedChatUnpinPayload("pin-old"));

    const auto currentPin = *channel.accessPinnedMessage();
    ASSERT_TRUE(currentPin.has_value());
    EXPECT_EQ(currentPin->pinId, "pin-new");
    EXPECT_EQ(channel.getMessageSnapshot().size(), messageCountBefore);
}

MessagePtr historyTestMessage(const QString &id, qint64 timestamp)
{
    auto message = std::make_shared<Message>();
    message->id = id;
    message->serverReceivedTime = QDateTime::fromMSecsSinceEpoch(timestamp);
    return message;
}

TEST(TwitchChannel, HistoryRecoveryCountsNewMessagesAndKeepsChatConnected)
{
    using namespace std::chrono_literals;
    using Connection = TwitchChannel::ChatConnection;
    using Service = TwitchChannel::ChatService;

    MockApplication app;
    TwitchChannel channel("recovery_fixture");
    channel.joined.invoke();
    const auto start = std::chrono::system_clock::time_point(5s);
    const auto end = start + 5s;
    const auto fromLive = historyTestMessage("from-live", 8000);
    channel.addMessage(fromLive, MessageContext::Original);

    TwitchChannelTestAccess::completeHistory(channel, start, end, nullptr);
    EXPECT_EQ(channel.chatStatus().history.state, Service::Failed);
    EXPECT_EQ(channel.chatStatus().badges.state, Service::Idle);
    EXPECT_EQ(channel.chatStatus().connection, Connection::Connected);

    const recentmessages::LoadResult partial{{
        historyTestMessage("out-of-range", 3000),
        historyTestMessage("first-recovered", 6500),
        fromLive, historyTestMessage("latest", 9200),
    }, true};
    TwitchChannelTestAccess::completeHistory(channel, start, end, &partial);

    EXPECT_EQ(channel.chatStatus().history.state, Service::Partial);
    EXPECT_EQ(channel.chatStatus().recoveredMessages, 2);
    EXPECT_EQ(channel.chatStatus().firstRecoveredMessage, "first-recovered");
    EXPECT_EQ(channel.countMessages(), 3);
    EXPECT_EQ(channel.findMessageByID(u"from-live"), fromLive);
    EXPECT_FALSE(channel.findMessageByID(u"out-of-range"));

    const recentmessages::LoadResult retried{partial.messages};
    TwitchChannelTestAccess::completeHistory(channel, start, end, &retried);
    EXPECT_EQ(channel.chatStatus().history.state, Service::Ready);
    EXPECT_EQ(channel.chatStatus().badges.state, Service::Idle);
    EXPECT_EQ(channel.chatStatus().recoveredMessages, 2);
    EXPECT_EQ(channel.countMessages(), 3);
}

TEST(TwitchChannel, QueuesReconnectRecoveryBehindAnActiveRequest)
{
    MockApplication app;
    app.settings.loadTwitchMessageHistoryOnConnect.setValue(true);
    TwitchChannel channel("recovery_fixture");
    TwitchChannelTestAccess::checkQueuedRecovery(channel);
}

TEST(TwitchChannel, BadgeRetryLeavesChatAndHistoryConnected)
{
    using namespace testing;
    using Connection = TwitchChannel::ChatConnection;
    using Service = TwitchChannel::ChatService;

    NiceMock<mock::Helix> helix;
    initializeHelix(&helix);
    MockApplication app;
    app.accounts.twitch.accounts.append(std::make_shared<TwitchAccount>(
        "fixture", "fixture-token", "fixture-client", "123456"));
    app.accounts.twitch.currentUsername = "fixture";
    app.accounts.twitch.load();

    const auto channel = std::make_shared<TwitchChannel>("recovery_fixture");
    TwitchChannelTestAccess::setRoomId(*channel, "999999");
    channel->joined.invoke();
    std::function<void(HelixChannelBadges)> finish;
    EXPECT_CALL(helix, getChannelBadges(QString("999999"), _, _))
        .WillOnce([](const auto &, auto, auto failure) {
            failure(HelixGetChannelBadgesError::Unknown, "Temporary error");
        })
        .WillOnce([&finish](const auto &, auto success, auto) {
            finish = std::move(success);
        });

    TwitchChannelTestAccess::requestChannelBadges(*channel);
    EXPECT_EQ(channel->chatStatus().badges.state, Service::Failed);
    channel->retryChannelBadges();
    EXPECT_EQ(channel->chatStatus().badges.state, Service::Loading);
    channel->retryChannelBadges();

    ASSERT_TRUE(finish);
    finish(HelixChannelBadges(QJsonObject{{"data", QJsonArray{}}}));
    EXPECT_EQ(channel->chatStatus().badges.state, Service::Ready);
    EXPECT_EQ(channel->chatStatus().history.state, Service::Idle);
    EXPECT_EQ(channel->chatStatus().connection, Connection::Connected);
}

TEST(TwitchChannel, ReportsOnlyHistoryThatFitsInTheMessageBuffer)
{
    MockApplication app;
    Channel channel("recovery_fixture", Channel::Type::None, 3);
    const auto live = historyTestMessage("live", 9000);
    const auto old = historyTestMessage("old", 5000);
    const auto recovered = historyTestMessage("recovered", 7500);
    channel.addMessage(historyTestMessage("already-held", 8000),
                       MessageContext::Original);
    channel.addMessage(live, MessageContext::Original);

    const auto added = channel.fillInMissingMessages({old, recovered, recovered, live});
    ASSERT_EQ(added.size(), 1);
    EXPECT_EQ(added.front(), recovered);
    EXPECT_EQ(channel.countMessages(), 3);
    EXPECT_FALSE(channel.findMessageByID(u"old"));
}

}  // namespace

}  // namespace chatterino
