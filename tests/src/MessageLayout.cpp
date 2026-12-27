// SPDX-FileCopyrightText: 2024 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/layouts/MessageLayout.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "mocks/BaseApplication.hpp"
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
