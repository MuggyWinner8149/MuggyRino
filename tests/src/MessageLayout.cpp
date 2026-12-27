// SPDX-FileCopyrightText: 2024 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/layouts/MessageLayout.hpp"

#include "Application.hpp"
#include "common/ChatMessageStyle.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "mocks/BaseApplication.hpp"
#include "providers/twitch/TwitchChatEvent.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"

#include <QDebug>
#include <QString>

#include <memory>

using namespace chatterino;

TEST(MessageSearchText, PreservesFormattingAndIndependentClones)
{
    Message message;
    message.loginName = QStringLiteral("sample");
    message.localizedName = QStringLiteral("名前");
    message.messageText = QStringLiteral("hello   chat 😀");
    const auto suffix = QStringLiteral("extra");
    for (const auto &name :
         {message.loginName, message.localizedName,
          QStringLiteral("sample(名前)"), QStringLiteral("custom nickname")})
    {
        const auto expected =
            name + QStringLiteral(" 名前 sample: hello   chat 😀 extra");
        message.setTwitchSearchText(name, suffix);
        EXPECT_EQ(message.searchText(), expected);
        for (const auto &needle : {QStringLiteral("SAMPLE"),
                                   QStringLiteral("chat 😀"),
                                   QStringLiteral("名前"),
                                   QStringLiteral("sample(名"),
                                   QStringLiteral("sample: hello"),
                                   QStringLiteral("not present")})
        {
            EXPECT_EQ(message.searchTextContains(needle),
                      expected.contains(needle, Qt::CaseInsensitive));
        }
        auto copy = message.clone();
        copy->messageText = QStringLiteral("a translation");
        EXPECT_EQ(copy->searchText(), expected);
        message.appendSearchText(QStringLiteral(" header"));
        EXPECT_EQ(message.searchText(), expected + QStringLiteral(" header"));
    }
}

TEST(ChatMessageStyles, MatchesTwitchMetadataAndRoundTripsSplitRules)
{
    Message message;
    message.userID = QStringLiteral("55");
    message.loginName = QStringLiteral("viewer");
    message.replyTargetLogin = std::make_unique<const QString>(QStringLiteral("host"));
    message.flags.set(MessageFlag::ReplyMessage, MessageFlag::FirstMessage);
    message.sharedChatSourceId = QStringLiteral("123");

    const auto targets = chatStyleTargets(message, QStringLiteral("HOST"));
    ASSERT_FALSE(targets.empty());
    EXPECT_EQ(targets.front().match, ChatStyleMatch::RepliesToMe);
    EXPECT_FALSE(targets.front().matches(message, QStringLiteral("otheraccount")));
    EXPECT_TRUE(targets.front().matches(*message.clone(), QStringLiteral("host")));

    const ChatStyleTarget shared{ChatStyleMatch::SharedSource, QStringLiteral("123"), QStringLiteral("Friend")};
    EXPECT_TRUE(shared.matches(message, {}));
    const ChatStyleTarget otherSource{ChatStyleMatch::SharedSource, QStringLiteral("321"), {}};
    EXPECT_FALSE(otherSource.matches(message, {}));

    const ChatMessageStyles styles{{.target = shared,
                                    .fontFamily = QStringLiteral("Menlo"),
                                    .textColor = QColor("#ffd0ff"),
                                    .accent = QColor("#a875ff"),
                                    .textScale = 135,
                                    .spacing = 3,
                                    .stillEmotes = true,
                                    .playAlert = true}};
    auto restored = readChatMessageStyles(writeChatMessageStyles(styles));
    ASSERT_EQ(restored.size(), 1);
    EXPECT_TRUE(restored.front().target.sameMatch(shared));
    EXPECT_EQ(restored.front().fontFamily, styles.front().fontFamily);
    EXPECT_EQ(restored.front().textColor, styles.front().textColor);
    EXPECT_EQ(restored.front().accent, styles.front().accent);
    EXPECT_EQ(restored.front().textScale, 135);
    EXPECT_EQ(restored.front().spacing, 3);
    EXPECT_TRUE(restored.front().stillEmotes);
    EXPECT_TRUE(restored.front().playAlert);
}

namespace {

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : windowManager(this->args, this->paths_, this->settings, this->theme,
                        this->fonts)
    {
    }

    WindowManager *getWindows() override
    {
        return &this->windowManager;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    AccountController accounts;
    WindowManager windowManager;
};

constexpr int WIDTH = 300;

TEST(TwitchChatEvents, PrivateMessageLayoutIsVisibleOnlyWithTheOwnerContext)
{
    MockApplication app;
    auto message = std::make_shared<Message>();
    message->id = QStringLiteral("message-123");
    message->flags.set(MessageFlag::OwnAutoModReceipt, MessageFlag::DoNotLog);
    message->twitchChatEvent = TwitchChatEvent::make(TwitchChatEventKind::Held,
        QStringLiteral("123"), {}, {}, QStringLiteral("A private held draft"));
    EXPECT_FALSE(message->searchTextContains(QStringLiteral("private held")));
    EXPECT_FALSE(message->toJson().value("messageText").toString().contains(QStringLiteral("private held")));

    MessageColors colors;
    MessageLayout layout(message);
    MessageLayoutContext context{.messageColors = colors,
                                 .flags = MessageElementFlag::Text,
                                 .width = WIDTH,
                                 .message = *message};
    layout.layout(context, true);
    EXPECT_EQ(layout.getHeight(), 0);
    context.showTwitchChatEvent = true;
    layout.layout(context, true);
    EXPECT_GT(layout.getHeight(), 0);
    context.showTwitchChatEvent = false;
    layout.layout(context, true);
    EXPECT_EQ(layout.getHeight(), 0);
}

class MessageLayoutTest
{
public:
    // "aaaaaaaa bbbbbbbb cccccccc"
    MessageLayoutTest(const QString &text)
    {
        MessageBuilder builder;
        builder.append(
            std::make_unique<TextElement>(text, MessageElementFlag::Text));
        this->layout = std::make_unique<MessageLayout>(builder.release());
        MessageColors colors;
        this->layout->layout(
            {
                .messageColors = colors,
                .flags = MessageElementFlag::Text,
                .width = WIDTH,
                .scale = 1,
                .imageScale = 1,
                .selectedChannel = nullptr,
                .message = *this->layout->getMessage(),
            },
            false);
    }

    MockApplication mockApplication;
    std::unique_ptr<MessageLayout> layout;
};

}  // namespace

TEST(TextElement, BasicCase)
{
    auto test = MessageLayoutTest("abc");

    // Simulate we are clicking on the first word
    auto point = QPoint(WIDTH / 20, test.layout->getHeight() / 2);

    const auto *hoveredElement = test.layout->getElementAt(point);
    ASSERT_NE(hoveredElement, nullptr);

    const auto [wordStart, wordEnd] =
        test.layout->getWordBounds(hoveredElement, point);

    EXPECT_EQ(wordStart, 0);
    EXPECT_EQ(wordEnd, 3);
}

TEST(MessageLayout, ChatAppearanceRelayoutsExistingMessages)
{
    auto test = MessageLayoutTest("Readable chat");
    const int defaultHeight = test.layout->getHeight();
    const MessageColors colors;
    MessageLayoutContext context{
        .messageColors = colors,
        .flags = MessageElementFlag::Text,
        .width = WIDTH,
        .message = *test.layout->getMessage(),
        .extraLineSpacing = 4,
    };

    EXPECT_TRUE(test.layout->layout(context, false));
    EXPECT_EQ(test.layout->getHeight(), defaultHeight + 4);

    context.extraLineSpacing = 0;
    context.textScaleMultiplier = 1.5F;
    EXPECT_TRUE(test.layout->layout(context, false));
    EXPECT_GT(test.layout->getHeight(), defaultHeight);

    context.textScaleMultiplier = 1.F;
    EXPECT_TRUE(test.layout->layout(context, false));
    EXPECT_EQ(test.layout->getHeight(), defaultHeight);
}
