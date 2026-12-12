// SPDX-FileCopyrightText: 2024 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/NotebookTab.hpp"

#include "common/Channel.hpp"
#include "common/Literals.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "gmock/gmock.h"
#include "mocks/BaseApplication.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "widgets/Notebook.hpp"

#include <QDebug>
#include <QString>

using namespace chatterino;
using ::testing::Exactly;

namespace {

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : theme(this->paths_)
        , fonts(this->settings)
        , windowManager(this->args, this->paths_, this->settings, this->theme,
                        this->fonts)
    {
    }
    Theme *getThemes() override
    {
        return &this->theme;
    }

    HotkeyController *getHotkeys() override
    {
        return &this->hotkeys;
    }

    Fonts *getFonts() override
    {
        return &this->fonts;
    }

    WindowManager *getWindows() override
    {
        ++this->windowLookups;
        return &this->windowManager;
    }

    Theme theme;
    HotkeyController hotkeys;
    Fonts fonts;
    WindowManager windowManager;
    int windowLookups = 0;
};

class MockNotebookTab : public NotebookTab
{
public:
    explicit MockNotebookTab(Notebook *notebook)
        : NotebookTab(notebook)
    {
    }

    MOCK_METHOD(void, update, (), (override));
};

class NotebookTabFixture : public ::testing::Test
{
protected:
    NotebookTabFixture()
        : notebook(nullptr)
        , tab(&this->notebook)
    {
    }

    MockApplication mockApplication;
    Notebook notebook;
    MockNotebookTab tab;
};

}  // namespace

/// The highlight state must settable
TEST_F(NotebookTabFixture, SetHighlightState)
{
    EXPECT_CALL(this->tab, update).Times(Exactly(1));
    EXPECT_EQ(this->tab.highlightState(), HighlightState::None);
    this->tab.setHighlightState(HighlightState::NewMessage);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::NewMessage);
}

/// The highlight state must be able to "upgrade" from NewMessage to Highlighted
TEST_F(NotebookTabFixture, UpgradeHighlightState)
{
    EXPECT_CALL(this->tab, update).Times(Exactly(2));
    EXPECT_EQ(this->tab.highlightState(), HighlightState::None);
    this->tab.setHighlightState(HighlightState::NewMessage);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::NewMessage);
    this->tab.setHighlightState(HighlightState::Highlighted);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::Highlighted);
}

/// The highlight state must stay as NewMessage when called twice
TEST_F(NotebookTabFixture, SameHighlightStateNewMessage)
{
    EXPECT_CALL(this->tab, update).Times(Exactly(1));
    EXPECT_EQ(this->tab.highlightState(), HighlightState::None);
    this->tab.setHighlightState(HighlightState::NewMessage);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::NewMessage);
    this->tab.setHighlightState(HighlightState::NewMessage);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::NewMessage);
}

/// The highlight state must stay as Highlighted when called twice, and must not call update more than once
TEST_F(NotebookTabFixture, SameHighlightStateHighlighted)
{
    EXPECT_CALL(this->tab, update).Times(Exactly(1));
    EXPECT_EQ(this->tab.highlightState(), HighlightState::None);
    this->tab.setHighlightState(HighlightState::Highlighted);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::Highlighted);
    this->tab.setHighlightState(HighlightState::Highlighted);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::Highlighted);
}

/// The highlight state must not downgrade from Highlighted to NewMessage
TEST_F(NotebookTabFixture, DontDowngradeHighlightState)
{
    EXPECT_CALL(this->tab, update).Times(Exactly(1));
    EXPECT_EQ(this->tab.highlightState(), HighlightState::None);
    this->tab.setHighlightState(HighlightState::Highlighted);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::Highlighted);
    this->tab.setHighlightState(HighlightState::NewMessage);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::Highlighted);
}

TEST_F(NotebookTabFixture, RepeatedUnreadSkipsWindowScanForTheSameSplit)
{
    ChannelView first(nullptr);
    ChannelView second(nullptr);
    first.setChannel(std::make_shared<Channel>(QStringLiteral("first"),
                                               Channel::Type::None));
    second.setChannel(std::make_shared<Channel>(QStringLiteral("second"),
                                                Channel::Type::None));
    ASSERT_NE(first.getID(), second.getID());
    const TabHighlight unread{.state = HighlightState::NewMessage};

    EXPECT_CALL(this->tab, update).Times(Exactly(3));
    const auto initialLookups = this->mockApplication.windowLookups;
    this->tab.updateHighlightState(unread, first);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::NewMessage);
    EXPECT_EQ(this->mockApplication.windowLookups, initialLookups + 1);

    for (int i = 0; i < 100; ++i)
    {
        this->tab.updateHighlightState(unread, first);
    }
    EXPECT_EQ(this->mockApplication.windowLookups, initialLookups + 1);

    this->tab.updateHighlightState(unread, second);
    EXPECT_EQ(this->mockApplication.windowLookups, initialLookups + 2);
    this->tab.updateHighlightState({.state = HighlightState::Highlighted}, first);
    EXPECT_EQ(this->mockApplication.windowLookups, initialLookups + 3);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::Highlighted);

    this->tab.newHighlightSourceAdded(first);
    EXPECT_EQ(this->tab.highlightState(), HighlightState::NewMessage);
}
