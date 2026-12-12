// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/ChannelView.hpp"

#include "common/Channel.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "widgets/Scrollbar.hpp"
#include "widgets/buttons/LabelButton.hpp"

#include <algorithm>
#include <memory>
#include <QApplication>
#include <QLabel>

using namespace chatterino;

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

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    WindowManager windowManager;
    mock::MockTwitchIrcServer twitch;
};

}  // namespace

TEST(ChannelViewTest, GoToBottomGeometryUpdatesWhenScaleChanges)
{
    MockApplication mockApplication;

    ChannelView view(nullptr);
    view.resize(320, 180);

    const auto widgets = view.findChildren<QWidget *>();
    const auto it = std::find_if(widgets.begin(), widgets.end(), [](QWidget *w) {
        return dynamic_cast<LabelButton *>(w) != nullptr;
    });
    auto *button =
        it == widgets.end() ? nullptr : dynamic_cast<LabelButton *>(*it);
    ASSERT_NE(button, nullptr);

    auto *scrollbar = view.scrollbar();
    ASSERT_NE(scrollbar, nullptr);

    auto *label = button->findChild<QLabel *>();
    ASSERT_NE(label, nullptr);

    const auto initialHeight = button->height();
    const auto initialScrollbarWidth = scrollbar->width();
    const auto initialLabelFontHeight = label->fontMetrics().height();
    const auto initialFont = button->font();
    EXPECT_EQ(label->font(), initialFont);
    EXPECT_EQ(initialFont,
              mockApplication.getFonts()->getFont(FontStyle::UiMedium, 1.F));

    view.setOverrideScale(1.5F);

    EXPECT_GT(button->height(), initialHeight);
    EXPECT_GT(scrollbar->width(), initialScrollbarWidth);
    EXPECT_GT(label->fontMetrics().height(), initialLabelFontHeight);
    EXPECT_EQ(label->font(), button->font());
    EXPECT_LE(label->fontMetrics().height(), button->height());
    EXPECT_EQ(button->height(), int(view.scale() * 26));
    EXPECT_EQ(button->geometry().bottom(), view.rect().bottom());
    EXPECT_EQ(button->width(), view.width());
    EXPECT_EQ(scrollbar->width(), int(view.scale() * 16));
    view.setOverrideScale(1.F);
    EXPECT_EQ(label->font(), initialFont);
}

TEST(ChannelViewTest, PrependingChatPreservesTheVisibleMessage)
{
    MockApplication mockApplication;

    QWidget surface;
    surface.resize(430, 180);
    ChannelView view(&surface, ChannelView::Context::UserCard, 64);
    view.resize(surface.size());
    const auto source =
        std::make_shared<Channel>("fixture", Channel::Type::None, 64);
    view.setChannel(source);

    const auto message = [] {
        MessageBuilder builder;
        builder.appendOrEmplaceText("A fixture message", MessageColor::Text);
        return builder.release();
    };
    for (int i = 0; i < 24; ++i)
    {
        source->addMessage(message(), MessageContext::Repost);
    }
    surface.show();
    QApplication::processEvents();

    auto &bar = view.getScrollBar();
    ASSERT_GT(bar.getBottom(), 1.0);
    bar.setDesiredValue(bar.getBottom() - 1.0, false);
    const auto position = bar.getDesiredValue() - bar.getMinimum();

    std::vector<MessagePtr> older;
    for (int i = 0; i < 8; ++i)
    {
        older.push_back(message());
    }
    source->addMessagesAtStart(older);

    EXPECT_DOUBLE_EQ(bar.getDesiredValue() - bar.getMinimum(), position + 8.0);
    EXPECT_FALSE(bar.isAtBottom());
}

TEST(ChannelViewTest, ChatBurstsKeepMessagesAndCoalesceVisibleLayout)
{
    MockApplication mockApplication;
    QWidget surface;
    surface.resize(440, 180);

    constexpr int numChannels = 50;
    constexpr int burstSize = 40;
    struct Room {
        ChannelPtr source;
        std::unique_ptr<ChannelView> view;
    };
    std::vector<Room> rooms;
    rooms.reserve(numChannels);
    for (int i = 0; i < numChannels; ++i)
    {
        auto source = std::make_shared<Channel>(
            QStringLiteral("fixture%1").arg(i), Channel::Type::None, 128);
        auto view = std::make_unique<ChannelView>(
            &surface, ChannelView::Context::None, 128);
        view->resize(surface.size());
        view->hide();
        view->setChannel(source);
        view->channel()->lastDate_ = QDate::currentDate();
        rooms.push_back({std::move(source), std::move(view)});
    }

    auto &visibleRoom = rooms.front();
    surface.show();
    visibleRoom.view->show();
    const auto append = [&rooms](const QString &text) -> MessagePtr {
        MessageBuilder builder;
        builder.appendOrEmplaceText(text, MessageColor::Text);
        builder->messageText = text;
        MessagePtr message = builder.release();
        for (const auto &room : rooms)
        {
            room.source->addMessage(message, MessageContext::Repost);
        }
        return message;
    };
    for (int i = 0; i < burstSize; ++i)
    {
        append(QStringLiteral("First batch %1").arg(i));
    }
    QApplication::processEvents();

    auto *scrollbar = visibleRoom.view->scrollbar();
    ASSERT_TRUE(scrollbar->isVisible());
    ASSERT_TRUE(scrollbar->isAtBottom());
    int scrollUpdates = 0;
    int notifications = 0;
    pajlada::Signals::SignalHolder signals;
    signals.managedConnect(scrollbar->getDesiredValueChanged(), [&] {
        ++scrollUpdates;
    });
    signals.managedConnect(rooms.back().view->tabHighlightRequested,
                           [&](const TabHighlight &) {
                               ++notifications;
                           });

    MessagePtr latest;
    for (int i = 0; i < burstSize; ++i)
    {
        latest = append(QStringLiteral("Second batch %1").arg(i));
    }

    EXPECT_EQ(notifications, burstSize);
    EXPECT_EQ(scrollUpdates, 0);
    for (const auto &room : rooms)
    {
        EXPECT_EQ(room.source->countMessages(), 2 * burstSize);
        EXPECT_EQ(room.view->channel()->countMessages(), 2 * burstSize);
        EXPECT_EQ(room.view->channel()->getLastMessage(), latest);
    }
    QApplication::processEvents();
    EXPECT_EQ(scrollUpdates, 1);
    EXPECT_TRUE(scrollbar->isAtBottom());

    scrollbar->setDesiredValue(5, false);
    const auto manualPosition = scrollbar->getRelativeCurrentValue();
    append(QStringLiteral("New chat while scrolled up"));
    QApplication::processEvents();
    EXPECT_DOUBLE_EQ(scrollbar->getRelativeCurrentValue(), manualPosition);

    surface.showMinimized();
    QApplication::processEvents();
    const int updatesBeforeMinimizedMessage = scrollUpdates;
    append(QStringLiteral("New chat while minimized"));
    QApplication::processEvents();
    EXPECT_EQ(scrollUpdates, updatesBeforeMinimizedMessage);
    surface.showNormal();
    QApplication::processEvents();
    EXPECT_DOUBLE_EQ(scrollbar->getRelativeCurrentValue(), manualPosition);

    constexpr int wrappedMessages = 5;
    for (int i = 0; i < wrappedMessages; ++i)
    {
        append(QStringLiteral("A long chat message that wraps across lines. ")
                   .repeated(12));
    }
    visibleRoom.view->jumpToLiveForCommand();
    QApplication::processEvents();
    EXPECT_DOUBLE_EQ(scrollbar->getDesiredValue(), scrollbar->getBottom());
    EXPECT_TRUE(scrollbar->isAtBottom());

    visibleRoom.view->hide();
    auto &hiddenRoom = rooms.back();
    hiddenRoom.view->show();
    QApplication::processEvents();
    EXPECT_TRUE(hiddenRoom.view->scrollbar()->isAtBottom());
    EXPECT_EQ(hiddenRoom.view->getMessagesSnapshot().size(),
              2 * burstSize + 2 + wrappedMessages);
}
