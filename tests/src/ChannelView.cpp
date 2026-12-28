// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/ChannelView.hpp"

#include "common/Channel.hpp"
#include "controllers/sound/ISoundController.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "singletons/Paths.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "util/WindowVisibility.hpp"
#include "widgets/Scrollbar.hpp"
#include "widgets/buttons/LabelButton.hpp"

#include <algorithm>
#include <memory>
#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QPointingDevice>
#include <QThread>
#include <QWheelEvent>

using namespace chatterino;

namespace {

class RecordingSound : public ISoundController
{
public:
    void play(const QUrl &) override
    {
    }

    void playScrollCue(const QUrl &sound) override
    {
        this->scrollCues.push_back(sound);
    }

    std::vector<QUrl> scrollCues;
};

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

    ISoundController *getSound() override
    {
        return &this->sound;
    }

    WindowManager windowManager;
    mock::MockTwitchIrcServer twitch;
    RecordingSound sound;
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

TEST(ChannelViewTest, JumpToLiveCanReturnToTheSameReadingSpot)
{
    MockApplication app;
    QWidget surface;
    surface.resize(380, 165);
    ChannelView view(&surface, ChannelView::Context::None, 64);
    view.resize(surface.size());
    const auto source = std::make_shared<Channel>("reading", Channel::Type::None, 64);
    view.setChannel(source);
    for (int i = 0; i < 30; ++i)
    {
        MessageBuilder builder;
        builder.appendOrEmplaceText(QStringLiteral("A wrapped test message ").repeated(6),
                                    MessageColor::Text);
        source->addMessage(builder.release(), MessageContext::Repost);
    }
    surface.show();
    QApplication::processEvents();

    auto &bar = view.getScrollBar();
    ASSERT_GT(bar.getBottom() - bar.getMinimum(), 7.0);
    bar.setDesiredValue(bar.getMinimum() + 6.5, false);
    const auto saved = view.captureReadingAnchor();
    ASSERT_TRUE(saved);
    EXPECT_DOUBLE_EQ(saved->fraction, 0.5);

    view.jumpToLiveForCommand();
    ASSERT_TRUE(bar.isAtBottom());
    view.jumpToLiveForCommand();
    EXPECT_TRUE(view.hasReadingReturnPoint());
    source->addMessage(makeSystemMessage(QStringLiteral("A newer message")),
                       MessageContext::Repost);
    QApplication::processEvents();

    ASSERT_TRUE(view.returnToReadingSpot());
    const auto restored = view.captureReadingAnchor();
    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->message, saved->message);
    EXPECT_DOUBLE_EQ(restored->fraction, saved->fraction);
    EXPECT_FALSE(view.hasReadingReturnPoint());
}

TEST(ChannelViewTest, ReadingSpotExpiresSafelyAndStaysInItsOwnChat)
{
    MockApplication app;
    QWidget surface;
    surface.resize(365, 150);
    ChannelView view(&surface, ChannelView::Context::None, 24);
    view.resize(surface.size());
    const auto source = std::make_shared<Channel>("first", Channel::Type::None, 24);
    view.setChannel(source);
    for (int i = 0; i < 24; ++i)
    {
        source->addMessage(makeSystemMessage(QStringLiteral("Older test message %1").arg(i)),
                           MessageContext::Repost);
    }
    surface.show();
    QApplication::processEvents();

    auto &bar = view.getScrollBar();
    ASSERT_GT(bar.getBottom() - bar.getMinimum(), 3.0);
    bar.setDesiredValue(bar.getMinimum() + 2.5, false);
    view.jumpToLiveForCommand();
    ASSERT_TRUE(view.hasReadingReturnPoint());
    for (int i = 0; i < 24; ++i)
    {
        source->addMessage(makeSystemMessage(QStringLiteral("Newer test message %1").arg(i)),
                           MessageContext::Repost);
    }
    QApplication::processEvents();
    const auto positionAfterEviction = bar.getDesiredValue();
    EXPECT_FALSE(view.returnToReadingSpot());
    EXPECT_FALSE(view.hasReadingReturnPoint());
    EXPECT_DOUBLE_EQ(bar.getDesiredValue(), positionAfterEviction);

    bar.setDesiredValue(bar.getMinimum() + 2.5, false);
    view.jumpToLiveForCommand();
    ASSERT_TRUE(view.hasReadingReturnPoint());
    view.setChannel(std::make_shared<Channel>("second", Channel::Type::None, 24));
    EXPECT_FALSE(view.hasReadingReturnPoint());
    EXPECT_FALSE(view.returnToReadingSpot());
}

TEST(ChannelViewTest, ScrollSpeedDirectionAndSmoothingApplyImmediately)
{
    MockApplication app;
    app.settings.enableSmoothScrolling = false;

    QWidget surface;
    surface.resize(400, 180);
    ChannelView view(&surface, ChannelView::Context::None, 100);
    view.resize(surface.size());
    auto channel = std::make_shared<Channel>("scrolling", Channel::Type::None);
    view.setChannel(channel);
    view.channel()->lastDate_ = QDate::currentDate();
    for (int i = 0; i < 75; ++i)
    {
        MessageBuilder builder;
        builder.appendOrEmplaceText("A chat message", MessageColor::Text);
        channel->addMessage(builder.release(), MessageContext::Repost);
    }
    surface.show();
    QApplication::processEvents();

    auto &bar = view.getScrollBar();
    ASSERT_TRUE(bar.isVisible());
    const auto start = bar.getMinimum() + 25.5;
    ASSERT_GT(bar.getBottom(), start);
    const QPoint local{14, 14};
    const auto global = view.mapToGlobal(local);
    const QPointingDevice mouse("Test mouse", 1, QInputDevice::DeviceType::Mouse,
                                QPointingDevice::PointerType::Generic,
                                QInputDevice::Capability::Position, 1, 3);
    const auto sendScroll = [&](int pixels, int angle,
                                bool systemInverted = false,
                                Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                                Qt::ScrollPhase phase = Qt::NoScrollPhase) {
        QWheelEvent event(local, global, {0, pixels}, {0, angle}, Qt::NoButton,
                          modifiers,
                          phase == Qt::NoScrollPhase && pixels != 0
                              ? Qt::ScrollUpdate
                              : phase,
                          systemInverted, Qt::MouseEventSynthesizedByApplication,
                          &mouse);
        QApplication::sendEvent(&view, &event);
    };
    const auto distanceUp = [&](int pixels, int angle) {
        bar.setDesiredValue(start);
        sendScroll(pixels, angle, true);
        return start - bar.getDesiredValue();
    };

    const auto baseTrackpadDistance = distanceUp(2, 120);
    ASSERT_GT(baseTrackpadDistance, 0.0);
    ASSERT_LT(baseTrackpadDistance, 0.5);
    const auto baseWheelDistance = distanceUp(0, 2);
    ASSERT_GT(baseWheelDistance, 0.0);

    app.settings.mouseScrollMultiplier = 2.F;
    EXPECT_NEAR(distanceUp(2, 120), 2 * baseTrackpadDistance, 0.00001);
    app.settings.trackpadScrollMultiplier = 0.5F;
    EXPECT_NEAR(distanceUp(2, 120), 0.5 * baseTrackpadDistance, 0.00001);
    EXPECT_NEAR(distanceUp(0, 2), 2 * baseWheelDistance, 0.00001);

    app.settings.reverseChatScrolling = true;
    EXPECT_NEAR(distanceUp(2, 120), -0.5 * baseTrackpadDistance, 0.00001);
    EXPECT_NEAR(distanceUp(0, 2), -2 * baseWheelDistance, 0.00001);

    app.settings.reverseChatScrolling = false;
    app.settings.enableSmoothScrolling = true;
    bar.setDesiredValue(start);
    sendScroll(0, 12);
    EXPECT_LT(bar.getDesiredValue(), start);
    EXPECT_DOUBLE_EQ(bar.getCurrentValue(), start);
    sendScroll(2, 0);
    EXPECT_DOUBLE_EQ(bar.getCurrentValue(), bar.getDesiredValue());
    sendScroll(0, 12);
    app.settings.enableSmoothScrolling = false;
    sendScroll(0, 12);
    EXPECT_DOUBLE_EQ(bar.getCurrentValue(), bar.getDesiredValue());

    bar.setDesiredValue(start);
    sendScroll(0, 120, false, Qt::ControlModifier);
    EXPECT_DOUBLE_EQ(bar.getDesiredValue(), start);
    sendScroll(0, 10000);
    EXPECT_DOUBLE_EQ(bar.getDesiredValue(), bar.getMinimum());
    sendScroll(0, -10000);
    EXPECT_DOUBLE_EQ(bar.getDesiredValue(), bar.getBottom());
    EXPECT_EQ(channel->countMessages(), 75);

    EXPECT_TRUE(app.sound.scrollCues.empty());
    const auto cueFile = app.getPaths().settingsDirectory + "/scroll-cue.wav";
    app.settings.chatScrollSoundFile = cueFile;
    app.settings.playChatScrollSound = true;
    sendScroll(0, -120);
    sendScroll(2, 0, false, Qt::NoModifier, Qt::ScrollMomentum);
    EXPECT_TRUE(app.sound.scrollCues.empty());
    sendScroll(2, 0);
    ASSERT_EQ(app.sound.scrollCues.size(), 1);
    EXPECT_EQ(app.sound.scrollCues.front(), QUrl::fromLocalFile(cueFile));
}

TEST(ChannelViewTest, ChatBurstsKeepMessagesAndCoalesceVisibleLayout)
{
    MockApplication mockApplication;
    QWidget surface;
    surface.setWindowFlag(Qt::WindowStaysOnTopHint);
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
    surface.raise();
    visibleRoom.view->show();
    QElapsedTimer exposure;
    exposure.start();
    while (!WindowVisibility::canDraw(visibleRoom.view.get()) &&
           exposure.elapsed() < 2000)
    {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    ASSERT_TRUE(WindowVisibility::canDraw(visibleRoom.view.get()));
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
