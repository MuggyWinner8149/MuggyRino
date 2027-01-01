// SPDX-FileCopyrightText: 2024 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/AskMuggyActions.hpp"
#include "widgets/dialogs/AskMuggyDialog.hpp"
#include "widgets/splits/SplitInput.hpp"

#include "common/Channel.hpp"
#include "common/Literals.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/Command.hpp"
#include "controllers/commands/CommandController.hpp"
#include "controllers/filters/FilterRecord.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "messages/layouts/MessageLayout.hpp"
#include "messages/MessageBuilder.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/youtube/YouTubeChatServer.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "util/MultiChannel.hpp"
#include "util/PaletteFavorites.hpp"
#include "widgets/buttons/DrawnButton.hpp"
#include "widgets/buttons/LabelButton.hpp"
#include "widgets/buttons/SvgButton.hpp"
#include "widgets/dialogs/PollDialog.hpp"
#include "widgets/dialogs/PowerCommandPalette.hpp"
#include "widgets/dialogs/SelectChannelDialog.hpp"
#include "widgets/dialogs/TestDriveDialog.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/helper/ResizingTextEdit.hpp"
#include "widgets/helper/SettingsDialogTab.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/Scrollbar.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/SettingsPage.hpp"
#include "widgets/settingspages/SettingWidget.hpp"
#include "widgets/splits/ClosedSplits.hpp"
#include "widgets/splits/RecordedChatView.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/splits/SplitHeader.hpp"
#include "widgets/Window.hpp"

#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QString>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <array>

using namespace chatterino;
using namespace Qt::Literals::StringLiterals;
using ::testing::Exactly;

namespace {

class TestableSplitInput : public SplitInput
{
public:
    using SplitInput::SplitInput;
    using SplitInput::addSavedDraftActions;
    using SplitInput::handleSendMessage;
    using SplitInput::makeDestinationCheck;
    using SplitInput::setSendDestinationLocked;
    using SplitInput::updateActionRowCompactness;
    using SplitInput::ui_;
};

class CapturingChannel : public Channel
{
public:
    explicit CapturingChannel(const QString &name)
        : Channel(name, Channel::Type::Misc)
    {
    }

    void sendMessage(const QString &text) override
    {
        this->sent.append(text);
    }

    QStringList sent;
};

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : windowManager(this->args, this->paths_, this->settings, this->theme,
                        this->fonts)
        , commands(this->paths_)
    {
    }

    HotkeyController *getHotkeys() override
    {
        return &this->hotkeys;
    }

    WindowManager *getWindows() override
    {
        return &this->windowManager;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    CommandController *getCommands() override
    {
        return &this->commands;
    }

    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    HotkeyController hotkeys;
    WindowManager windowManager;
    AccountController accounts;
    CommandController commands;
    mock::EmoteController emotes;
    mock::MockTwitchIrcServer twitch;
};

class SplitInputTest
    : public ::testing::TestWithParam<std::tuple<QString, QString>>
{
public:
    SplitInputTest()
        : split(new Split(nullptr))
        , input(this->split)
    {
    }

    MockApplication mockApplication;
    Split *split;
    SplitInput input;
};

class ReopenChatApplication : public MockApplication
{
public:
    ITwitchIrcServer *getTwitch() override
    {
        return &this->irc_;
    }

private:
    class AnonymousIrcServer : public mock::MockTwitchIrcServer
    {
    public:
        ChannelPtr getOrAddAnonymousChannel(const QString &name) override
        {
            return std::make_shared<TwitchChannel>(name, true);
        }
    } irc_;
};

}  // namespace

TEST(ReopenClosedChatTest, ReopensAnonymousChatWithItsSplitOptions)
{
    ReopenChatApplication app;
    Window window(WindowType::Popup, nullptr);
    auto &notebook = window.getNotebook();
    auto *originalTab = notebook.addPage(true);
    auto *otherTab = notebook.addPage(false);
    auto *chat = originalTab->appendNewSplit(false);
    chat->setChannel(
        app.getTwitch()->getOrAddAnonymousChannel(u"fixture_room"_s));
    chat->setModerationMode(true);
    chat->setCheckSpellingOverride(false);
    const auto filter = std::make_shared<FilterRecord>(
        u"Fixture filter"_s, u"channel.name == \"fixture_room\""_s);
    app.settings.filterRecords.append(filter);
    chat->setFilters({filter->getId()});
    const ChatAppearance appearance{.textSize = 130, .iconSize = 120};
    chat->setAppearanceAtScope(ChatAppearanceScope::Split, appearance);

    QMenu menu;
    window.addReopenClosedChatAction(menu);
    auto *reopen = menu.actions().front();
    EXPECT_FALSE(reopen->isVisible());

    chat->deleteFromContainer();
    notebook.select(otherTab);
    Q_EMIT menu.aboutToShow();
    ASSERT_TRUE(reopen->isVisible());
    reopen->trigger();

    EXPECT_EQ(notebook.getSelectedPage(), originalTab);
    auto *restored = originalTab->getSelectedSplit();
    ASSERT_NE(restored, nullptr);
    EXPECT_NE(restored, chat);
    const auto restoredChannel =
        std::dynamic_pointer_cast<TwitchChannel>(restored->getChannel());
    ASSERT_NE(restoredChannel, nullptr);
    EXPECT_EQ(restoredChannel->getName(), u"fixture_room"_s);
    EXPECT_TRUE(restoredChannel->isAnonymous());
    EXPECT_TRUE(restored->getModerationMode());
    EXPECT_EQ(restored->getFilters(), QList<QUuid>{filter->getId()});
    EXPECT_EQ(restored->checkSpellingOverride(), std::optional{false});
    EXPECT_EQ(restored->appearanceAtScope(ChatAppearanceScope::Split),
              appearance);
    Q_EMIT menu.aboutToShow();
    EXPECT_FALSE(reopen->isVisible());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

TEST(ReopenClosedChatTest, FallsBackAfterClosingTheOriginalTab)
{
    ReopenChatApplication app;
    Window window(WindowType::Popup, nullptr);
    auto &notebook = window.getNotebook();
    auto *origin = notebook.addPage(true);
    auto *survivor = notebook.addPage(false);

    for (const auto &name : {u"fixture_one"_s, u"fixture_two"_s})
    {
        auto *chat = origin->appendNewSplit(false);
        chat->setChannel(app.getTwitch()->getOrAddAnonymousChannel(name));
        chat->deleteFromContainer();
    }
    origin->appendNewSplit(false)->deleteFromContainer();
    notebook.removePage(origin);

    QMenu menu;
    window.addReopenClosedChatAction(menu);
    auto *reopen = menu.actions().front();
    ASSERT_TRUE(reopen->isVisible());
    // The removed tab may still exist until Qt processes deferred deletion.
    reopen->trigger();
    ASSERT_NE(survivor->getSelectedSplit(), nullptr);
    EXPECT_EQ(survivor->getSelectedSplit()->getChannel()->getName(),
              u"fixture_two"_s);

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    reopen->trigger();
    ASSERT_NE(survivor->getSelectedSplit(), nullptr);
    EXPECT_EQ(survivor->getSelectedSplit()->getChannel()->getName(),
              u"fixture_one"_s);
    EXPECT_EQ(survivor->getSplits().size(), 2);
    EXPECT_TRUE(ClosedSplits::empty());
}

TEST(ReopenClosedChatTest, KeepsMixedChatDestinationsAndReadOnlyMode)
{
    ReopenChatApplication app;
    Window window(WindowType::Popup, nullptr);
    auto *tab = window.getNotebook().addPage(true);
    auto *chat = tab->appendNewSplit(false);
    const std::array sources{
        MultiChannel::Spec{.name = u"fixture_one"_s, .anonymous = true},
        MultiChannel::Spec{.name = u"fixture_two"_s, .anonymous = true},
    };
    auto mixed = std::make_shared<MultiChannel>(
        sources, MultiChannelIndicatorMode::None);
    mixed->setActiveChannelIndex(1);
    chat->setChannel(IndirectChannel(mixed));
    chat->deleteFromContainer();
    mixed.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    QMenu menu;
    window.addReopenClosedChatAction(menu);
    ASSERT_TRUE(menu.actions().front()->isVisible());
    menu.actions().front()->trigger();

    ASSERT_NE(tab->getSelectedSplit(), nullptr);
    const auto restored = std::dynamic_pointer_cast<MultiChannel>(
        tab->getSelectedSplit()->getChannel());
    ASSERT_NE(restored, nullptr);
    ASSERT_EQ(restored->channels().size(), 2);
    EXPECT_EQ(restored->activeChannelIndex(), 1);
    EXPECT_EQ(restored->indicatorMode(), MultiChannelIndicatorMode::None);
    EXPECT_TRUE(restored->channels()[0].spec().anonymous);
    EXPECT_EQ(restored->channels()[1].channel->getName(), u"fixture_two"_s);
}

TEST(ReopenClosedChatTest, ReopensAllSplitsInTheirOriginalTabGroup)
{
    ReopenChatApplication app;
    Window window(WindowType::Popup, nullptr);
    auto &notebook = window.getNotebook();
    auto *before = notebook.addPage(false);
    auto *origin = notebook.addPage(true);
    auto *after = notebook.addPage(false);
    origin->getTab()->setCustomTitle(u"Fixture tab"_s);
    auto group = Notebook::TabGroupSnapshot{.id = u"undo-fixture"_s,
                                            .name = u"Fixture group"_s,
                                            .muted = true};
    notebook.restoreTabGroup(group);
    notebook.restorePageTabGroup(origin, group.id);
    notebook.finishRestoringTabGroups();
    const auto position = notebook.indexOf(origin);
    auto *first = origin->appendNewSplit(false);
    first->setChannel(
        app.getTwitch()->getOrAddAnonymousChannel(u"fixture_first"_s));
    const auto filter = std::make_shared<FilterRecord>(
        u"Fixture filter"_s, u"channel.name == \"fixture_first\""_s);
    app.settings.filterRecords.append(filter);
    first->setFilters({filter->getId()});
    const ChatAppearance appearance{.textSize = 130, .iconSize = 120};
    first->setAppearanceAtScope(ChatAppearanceScope::Split, appearance);
    auto *second = new Split(origin);
    origin->insertSplit(second, {.relativeSplit = first,
                                 .direction = SplitDirection::Below});
    second->setChannel(
        app.getTwitch()->getOrAddAnonymousChannel(u"fixture_second"_s));
    second->setCheckSpellingOverride(false);

    notebook.removePage(origin);
    EXPECT_TRUE(notebook.tabGroups().empty());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QMenu menu;
    notebook.addReopenClosedTabAction(menu);
    ASSERT_TRUE(menu.actions().front()->isVisible());
    menu.actions().front()->trigger();

    auto *restored = qobject_cast<SplitContainer *>(notebook.getSelectedPage());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(notebook.indexOf(restored), position);
    EXPECT_GE(notebook.indexOf(before), 0);
    EXPECT_GE(notebook.indexOf(after), 0);
    EXPECT_EQ(restored->getTab()->getCustomTitle(), u"Fixture tab"_s);
    EXPECT_EQ(notebook.pageTabGroup(restored), group.id);
    ASSERT_EQ(notebook.tabGroups().size(), 1);
    EXPECT_EQ(notebook.tabGroups().front().name, group.name);
    EXPECT_TRUE(notebook.tabGroups().front().muted);

    const auto descriptor = restored->buildDescriptor();
    const auto *tree = std::get_if<ContainerNodeDescriptor>(&descriptor);
    ASSERT_NE(tree, nullptr);
    EXPECT_TRUE(tree->vertical_);
    const auto splits = restored->getSplits();
    ASSERT_EQ(splits.size(), 2);
    for (const auto *split : splits)
    {
        const auto channel =
            std::dynamic_pointer_cast<TwitchChannel>(split->getChannel());
        ASSERT_NE(channel, nullptr);
        EXPECT_TRUE(channel->isAnonymous());
    }
    EXPECT_EQ(splits[0]->getChannel()->getName(), u"fixture_first"_s);
    EXPECT_EQ(splits[0]->getFilters(), QList<QUuid>{filter->getId()});
    EXPECT_EQ(splits[0]->appearanceAtScope(ChatAppearanceScope::Split),
              appearance);
    EXPECT_EQ(splits[1]->getChannel()->getName(), u"fixture_second"_s);
    EXPECT_EQ(splits[1]->checkSpellingOverride(), std::optional{false});
    Q_EMIT menu.aboutToShow();
    EXPECT_FALSE(menu.actions().front()->isVisible());
}

TEST(SplitInputTest, KeyboardButtonsExposeTheirNameAndRespectDisabledState)
{
    MockApplication app;
    BaseWidget parent;
    DrawnButton button(DrawnButton::Symbol::Kebab, {}, &parent);
    button.enableKeyboardNavigation(u"Chat actions"_s);
    int activations = 0;
    QObject::connect(&button, &Button::leftClicked, &parent,
                     [&] { ++activations; });
    const auto *accessible = QAccessible::queryAccessibleInterface(&button);
    ASSERT_NE(accessible, nullptr);
    EXPECT_EQ(accessible->role(), QAccessible::Button);
    EXPECT_EQ(accessible->text(QAccessible::Name), u"Chat actions"_s);
    EXPECT_NE(button.focusPolicy(), Qt::NoFocus);

    for (const int key : {Qt::Key_Space, Qt::Key_Return})
    {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&button, &press);
        QCoreApplication::sendEvent(&button, &release);
    }
    EXPECT_EQ(activations, 2);
    button.setEnabled(false);
    EXPECT_EQ(button.focusPolicy(), Qt::NoFocus);
    EXPECT_TRUE(accessible->state().disabled);
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(&button, &press);
    EXPECT_EQ(activations, 2);
}

TEST(SplitInputTest, KeyboardMenuOpensAndReturnsFocus)
{
    MockApplication app;
    BaseWidget parent;
    QLineEdit editor(&parent);
    DrawnButton button(DrawnButton::Symbol::Kebab, {}, &parent);
    button.move(10, 40);
    button.resize(30, 25);
    button.enableKeyboardNavigation(u"Chat actions"_s, true, &editor);
    auto menu = std::make_unique<QMenu>();
    menu->addAction(u"Featured Tools"_s);
    button.setMenu(std::move(menu));
    parent.show();
    parent.activateWindow();
    button.setFocus(Qt::ShortcutFocusReason);
    QCoreApplication::processEvents();

    QKeyEvent open(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(&button, &open);
    QCoreApplication::processEvents();
    ASSERT_TRUE(button.menu()->isVisible());

    QKeyEvent close(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(button.menu(), &close);
    QCoreApplication::processEvents();
    EXPECT_FALSE(button.menu()->isVisible());
    EXPECT_EQ(parent.focusWidget(), &editor);
}

TEST(SplitInputTest, SavedDraftMenuRequiresARegularSignedInRoom)
{
    MockApplication app;
    Split split(nullptr);
    TestableSplitInput input(&split);
    split.setChannel(IndirectChannel(
        std::make_shared<Channel>(u"fixture_room"_s, Channel::Type::Twitch)));
    input.setInputText(u"Unsaved chat"_s);

    QMenu anonymousRoom;
    input.addSavedDraftActions(&anonymousRoom);
    EXPECT_TRUE(anonymousRoom.isEmpty());

    split.setChannel(IndirectChannel(std::make_shared<Channel>(
        u"/whispers"_s, Channel::Type::TwitchWhispers)));
    input.setInputText(u"Private chat"_s);
    QMenu whispers;
    input.addSavedDraftActions(&whispers);
    EXPECT_TRUE(whispers.isEmpty());
}

TEST(SplitInputTest, LockedDestinationKeepsRoomDraftsAndBlocksFallback)
{
    MockApplication app;
    Split split(nullptr);
    TestableSplitInput input(&split);
    const auto first = std::make_shared<CapturingChannel>(u"first"_s);
    const auto second = std::make_shared<CapturingChannel>(u"second"_s);

    split.setChannel(IndirectChannel(first));
    input.setInputText(u"first chat draft"_s);
    input.setSendDestinationLocked(true);
    const auto firstKey = input.sendingDestinationKey();
    ASSERT_FALSE(firstKey.isEmpty());
    const auto canInsertIntoOriginalDraft = input.makeDestinationCheck();
    EXPECT_TRUE(canInsertIntoOriginalDraft());

    split.setChannel(IndirectChannel(second));
    EXPECT_TRUE(input.getInputText().isEmpty());
    EXPECT_FALSE(input.sendingDestination());
    EXPECT_FALSE(canInsertIntoOriginalDraft());
    input.setInputText(u"second chat draft"_s);
    input.handleSendMessage({});
    EXPECT_TRUE(first->sent.isEmpty());
    EXPECT_TRUE(second->sent.isEmpty());
    EXPECT_EQ(input.getInputText(), u"second chat draft"_s);

    split.setChannel(IndirectChannel(first));
    EXPECT_EQ(input.sendingDestinationKey(), firstKey);
    EXPECT_FALSE(canInsertIntoOriginalDraft());
    EXPECT_EQ(input.getInputText(), u"first chat draft"_s);
    input.handleSendMessage({});
    EXPECT_EQ(first->sent, QStringList{u"first chat draft"_s});
    EXPECT_TRUE(input.getInputText().isEmpty());

    split.setChannel(IndirectChannel(second));
    EXPECT_EQ(input.getInputText(), u"second chat draft"_s);
    input.setSendDestinationLocked(false);
    EXPECT_EQ(input.sendingDestination(), second);
    input.handleSendMessage({});
    EXPECT_EQ(second->sent, QStringList{u"second chat draft"_s});
}

TEST(SplitInputTest, ExpiredReplyDestinationKeepsDraft)
{
    MockApplication app;
    Split split(nullptr);
    TestableSplitInput input(&split);
    const auto selected = std::make_shared<CapturingChannel>(u"selected"_s);
    const auto fallback = std::make_shared<CapturingChannel>(u"fallback"_s);
    auto origin = std::make_shared<CapturingChannel>(u"origin"_s);
    split.setChannel(IndirectChannel(selected));
    auto message = std::make_shared<Message>();
    message->displayName = u"friend"_s;
    input.setInputText(u"an unfinished reply"_s);
    input.setReply(message, origin);
    EXPECT_EQ(input.sendingDestination(), origin);

    origin.reset();
    const auto draft = input.getInputText();
    split.setChannel(IndirectChannel(fallback));
    split.setChannel(IndirectChannel(selected));
    EXPECT_FALSE(input.sendingDestination());
    input.handleSendMessage({});
    EXPECT_EQ(input.getInputText(), draft);
    EXPECT_TRUE(selected->sent.isEmpty());
}

TEST_P(SplitInputTest, Reply)
{
    std::tuple<QString, QString> params = this->GetParam();
    auto [inputText, expected] = params;
    ASSERT_EQ("", this->input.getInputText());
    this->input.setInputText(inputText);
    ASSERT_EQ(inputText, this->input.getInputText());

    auto *message = new Message();
    message->displayName = "forsen";
    auto reply = MessagePtr(message);
    this->input.setReply(reply, {});
    QString actual = this->input.getInputText();
    ASSERT_EQ(expected, actual) << "Input text after setReply should be '"
                                << expected << "', but got '" << actual << "'";
}

INSTANTIATE_TEST_SUITE_P(
    SplitInput, SplitInputTest,
    testing::Values(
        // Ensure message is retained
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "Test message",
            // Expected text after replying to forsen
            "@forsen Test message "),

        // Ensure mention is stripped, no message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "@forsen",
            // Expected text after replying to forsen
            "@forsen "),

        // Ensure mention with space is stripped, no message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "@forsen ",
            // Expected text after replying to forsen
            "@forsen "),

        // Ensure mention is stripped, retain message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "@forsen Test message",
            // Expected text after replying to forsen
            "@forsen Test message "),

        // Ensure mention with comma is stripped, no message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "@forsen,",
            // Expected text after replying to forsen
            "@forsen "),

        // Ensure mention with comma is stripped, retain message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "@forsen Test message",
            // Expected text after replying to forsen
            "@forsen Test message "),

        // Ensure mention with comma and space is stripped, no message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "@forsen, ",
            // Expected text after replying to forsen
            "@forsen "),

        // Ensure it works with no message
        std::make_tuple<QString, QString>(
            // Pre-existing text in the input
            "",
            // Expected text after replying to forsen
            "@forsen ")));

TEST(ResizingTextEditTest, HeightForWidthUsesRequestedWidth)
{
    MockApplication mockApplication;

    ResizingTextEdit input;
    input.setPlainText(
        "this is a long enough message to wrap across multiple lines");

    auto wideHeight = static_cast<const QWidget &>(input).heightForWidth(320);
    auto narrowHeight = static_cast<const QWidget &>(input).heightForWidth(120);

    EXPECT_GT(narrowHeight, wideHeight);
}

TEST(SplitInputTest, ChannelPointsChromeStaysCompact)
{
    MockApplication mockApplication;
    mockApplication.settings.openRewardsWithChannelPointsClick = false;

    auto split = std::make_unique<Split>(nullptr);
    TestableSplitInput input(split.get());

    EXPECT_EQ(input.ui_.channelPointsLabel->font().pointSizeF(),
              input.ui_.textEditLength->font().pointSizeF());
    EXPECT_EQ(input.ui_.channelPointsLabel->toolTip(),
              QString("Channel Points (click to refresh)"));
    EXPECT_TRUE(input.ui_.channelPointsLabel->isHidden());

    mockApplication.settings.openRewardsWithChannelPointsClick = true;
#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS
    EXPECT_EQ(input.ui_.channelPointsLabel->toolTip(),
              QString("Channel Points (click to open rewards)"));
#else
    EXPECT_EQ(input.ui_.channelPointsLabel->toolTip(),
              QString("Channel Points (click to refresh)"));
#endif
    EXPECT_TRUE(input.ui_.channelPointsLabel->isHidden());
}

TEST(SplitInputTest, StatusLabelsReserveTextWidth)
{
    MockApplication mockApplication;
    mockApplication.settings.showMessageLength = true;
    mockApplication.settings.showSendWaitTimer = true;

    auto split = std::make_unique<Split>(nullptr);
    TestableSplitInput input(split.get());

    auto *counter = input.ui_.textEditLength;
    EXPECT_TRUE(counter->isHidden());
    EXPECT_EQ(counter->minimumWidth(), 0);

    const auto emoteButtonSize = input.ui_.emoteButton->size();
    input.setInputText("hello");
    EXPECT_EQ(counter->text(), QString("5"));
    EXPECT_FALSE(counter->isHidden());
    const auto counterWidth = counter->minimumWidth();
    EXPECT_GT(counterWidth, 0);

    input.setInputText(QString(123, u'a'));
    input.setSendWaitStatus("1:23");
    EXPECT_EQ(counter->text(), QString("123"));
    EXPECT_EQ(counter->minimumWidth(), counterWidth);
    EXPECT_EQ(input.ui_.buttonsRow->indexOf(counter), -1);
    EXPECT_GT(input.ui_.sendWaitStatus->minimumWidth(), 0);

    input.setInputText({});
    input.setSendWaitStatus({});
    EXPECT_TRUE(counter->isHidden());
    EXPECT_EQ(counter->minimumWidth(), 0);
    EXPECT_TRUE(input.ui_.sendWaitStatus->isHidden());
    EXPECT_EQ(input.ui_.sendWaitStatus->minimumWidth(), 0);
    EXPECT_EQ(input.ui_.emoteButton->size(), emoteButtonSize);
}

TEST(SplitReadingSpotTest, ReturnActionWorksInNormalAndNarrowSplits)
{
    struct VisibleSplitApplication : MockApplication {
        YouTubeChatServer *getYouTubeChatServer() override
        {
            return &this->youtube;
        }
        YouTubeChatServer youtube;
    } app;
    for (const auto width : {640, 320})
    {
        SCOPED_TRACE(width);
        auto channel = std::make_shared<Channel>("reading", Channel::Type::Direct);
        Split split(nullptr);
        split.resize(width, 280);
        split.setChannel(IndirectChannel(channel));
        for (int i = 0; i < 32; ++i)
        {
            channel->addMessage(
                makeSystemMessage(u"Reading spot sample %1"_s.arg(i)),
                MessageContext::Repost);
        }
        split.show();
        QCoreApplication::processEvents();
        EXPECT_EQ(split.width(), width);
        auto *header = split.findChild<SplitHeader *>();
        ASSERT_NE(header, nullptr);
        const auto buttons = header->findChildren<DrawnButton *>();
        const auto menuButton = std::ranges::find_if(buttons, [](const auto *button) {
            return button->accessibleName() == u"Split menu"_s;
        });
        ASSERT_NE(menuButton, buttons.end());
        auto *button = *menuButton;
        auto &view = split.getChannelView();
        auto &scrollbar = view.getScrollBar();
        ASSERT_GT(scrollbar.getBottom() - scrollbar.getMinimum(), 5.0);
        scrollbar.setDesiredValue(scrollbar.getMinimum() + 4.5, false);
        const auto saved = view.captureReadingAnchor();
        ASSERT_TRUE(saved);
        view.jumpToLiveForCommand();

        const QPoint local{2, 2};
        const auto global = button->mapToGlobal(local);
        QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, local, global,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(button, &press);
        QCoreApplication::sendEvent(button, &release);
        QCoreApplication::processEvents();
        auto *menu = button->menu();
        ASSERT_NE(menu, nullptr);
        ASSERT_TRUE(menu->isVisible());
        const auto actions = menu->actions();
        ASSERT_GE(actions.size(), 3);
        EXPECT_EQ(actions.at(0)->text(), u"Change channel"_s);
        EXPECT_EQ(actions.at(1)->text(), u"Search"_s);
        EXPECT_EQ(actions.at(2)->text(), u"Customize this chat"_s);
        const auto hasSubmenuAction = [&](QString group, QString label) {
            const auto found = std::ranges::find_if(actions, [&](auto *action) {
                return action->text() == group;
            });
            return found != actions.end() && (*found)->menu() &&
                   std::ranges::any_of((*found)->menu()->actions(),
                                       [&](auto *action) {
                       return action->text() == label;
                   });
        };
        EXPECT_TRUE(hasSubmenuAction(u"History"_s, u"Saved messages…"_s));
        EXPECT_TRUE(hasSubmenuAction(u"Window"_s, u"Pop out chat"_s));
        EXPECT_TRUE(hasSubmenuAction(u"Window"_s, u"Popup overlay"_s));
        const auto item = std::ranges::find_if(actions, [](const auto *action) {
            return action->text() == u"Back to reading spot"_s;
        });
        ASSERT_NE(item, actions.end());
        menu->setActiveAction(*item);
        EXPECT_EQ(menu->activeAction(), *item);
        EXPECT_TRUE(menu->actionGeometry(*item).isValid());
        menu->close();
        (*item)->trigger();

        const auto restored = view.captureReadingAnchor();
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->message, saved->message);
        EXPECT_DOUBLE_EQ(restored->fraction, saved->fraction);
        EXPECT_FALSE(view.hasReadingReturnPoint());
    }
}

TEST(MuggyRinoJourney, SimplifiedComposerKeepsActivePollAvailable)
{
    struct PollApplication : ReopenChatApplication {
        YouTubeChatServer *getYouTubeChatServer() override
        {
            return &this->youtube;
        }
        YouTubeChatServer youtube;
    } app;
    app.settings.enablePolls = true;
    app.settings.showPollButton = true;
    app.settings.hideEmojiButton = false;
    Split split(nullptr);
    auto channel = std::dynamic_pointer_cast<TwitchChannel>(
        app.getTwitch()->getOrAddAnonymousChannel(u"fixture_poll"_s));
    ASSERT_NE(channel, nullptr);
    split.setChannel(IndirectChannel(channel));
    split.resize(640, 330);
    split.show();
    QCoreApplication::processEvents();

    auto &input = split.getInput();
    auto *more = input.findChild<DrawnButton *>("composerMoreActionsButton");
    ASSERT_NE(more, nullptr);
    EXPECT_EQ(more->accessibleName(), u"More message actions"_s);
    EXPECT_FALSE(more->isVisible());

    channel->setActivePoll(TwitchChannel::PollEvent{
        .id = u"fixture"_s,
        .title = u"Sample poll"_s,
        .status = u"ACTIVE"_s,
        .choices = {{.id = u"one"_s, .title = u"One"_s},
                    {.id = u"two"_s, .title = u"Two"_s}},
        .durationSeconds = 60,
        .remainingDurationMilliseconds = 60000,
        .createdAt = QDateTime::currentDateTimeUtc(),
    });
    const auto actions = more->menu()->actions();
    const auto poll = std::ranges::find_if(actions, [](const auto *action) {
        return action->text() == u"Open poll"_s;
    });
    ASSERT_NE(poll, actions.end());

    for (const int width : {640, 240})
    {
        SCOPED_TRACE(width);
        split.resize(width, 330);
        QCoreApplication::processEvents();
        EXPECT_TRUE(more->isVisible());
        EXPECT_TRUE(input.rect().contains(
            QRect(more->mapTo(&input, QPoint{}), more->size())));
        const auto buttons = input.findChildren<SvgButton *>();
        EXPECT_TRUE(std::ranges::any_of(buttons, [](const auto *button) {
            return button->isVisible() &&
                   button->accessibleName() == u"Emote picker"_s;
        }));
    }
    split.raise();
    split.activateWindow();
    more->setFocus(Qt::TabFocusReason);
    QCoreApplication::processEvents();
    ASSERT_TRUE((*poll)->isVisible());
    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(more, &activate);
    QCoreApplication::processEvents();
    ASSERT_TRUE(more->menu()->isVisible());
    EXPECT_TRUE((*poll)->isVisible());
    EXPECT_EQ(std::ranges::count_if(actions, [](const auto *action) {
                  return action->isVisible();
              }),
              1);
    more->menu()->close();
    (*poll)->trigger();
    const auto widgets = split.findChildren<QWidget *>();
    const auto dialog = std::ranges::find_if(widgets, [](auto *widget) {
        return dynamic_cast<PollDialog *>(widget) != nullptr;
    });
    ASSERT_NE(dialog, widgets.end());
    EXPECT_TRUE((*dialog)->isVisible());
    (*dialog)->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    app.settings.showPollButton = false;
    EXPECT_TRUE(more->isHidden());
    app.settings.showPollButton = true;
    EXPECT_TRUE(more->isVisible());
    channel->setActivePoll(std::nullopt);
    EXPECT_TRUE(more->isHidden());
}

TEST(MuggyRinoJourney, AskMuggyPreviewsAndUndoesAnOfflinePlan)
{
    MockApplication app;
    Window window(WindowType::Popup, nullptr);
    auto *tab = window.getNotebook().addPage(true);
    auto *split = tab->appendNewSplit(false);
    split->setChannel(IndirectChannel(std::make_shared<Channel>(u"fixture-room"_s,
                                                                Channel::Type::Direct)));
    window.resize(650, 530);
    window.show();
    const auto original = split->appearanceAtScope(ChatAppearanceScope::Split);
    showAskMuggy(&window, split);
    auto *dialog = window.findChild<QDialog *>(u"askMuggyDialog"_s, Qt::FindDirectChildrenOnly);
    ASSERT_NE(dialog, nullptr);
    auto *apply = dialog->findChild<QPushButton *>(u"askMuggyApply"_s);
    auto *undo = dialog->findChild<QPushButton *>(u"askMuggyUndo"_s);
    auto *preview = dialog->findChild<QPlainTextEdit *>(u"askMuggyPreview"_s);
    ASSERT_NE(apply, nullptr);
    ASSERT_NE(undo, nullptr);
    ASSERT_NE(preview, nullptr);
    EXPECT_FALSE(apply->isEnabled());
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto sample = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == u"Try offline";
    });
    ASSERT_NE(sample, buttons.end());
    (*sample)->click();
    EXPECT_EQ(split->appearanceAtScope(ChatAppearanceScope::Split), original);
    EXPECT_TRUE(preview->toPlainText().contains(u"Offline preview"));
    ASSERT_TRUE(apply->isEnabled());

    for (int width : {620, 350})
    {
        dialog->resize(width, 620);
        QCoreApplication::processEvents();
        EXPECT_TRUE(dialog->rect().contains(QRect(apply->mapTo(dialog, QPoint{}), apply->size())));
    }
    apply->click();
    EXPECT_EQ(split->appearanceAtScope(ChatAppearanceScope::Split).textSize, 115);
    EXPECT_FALSE(apply->isEnabled());
    ASSERT_TRUE(undo->isEnabled());
    undo->click();
    EXPECT_EQ(split->appearanceAtScope(ChatAppearanceScope::Split), original);
}

TEST(MuggyRinoJourney, AskMuggyAppliesNamedFilterWithoutReplacingExistingOnes)
{
    MockApplication app;
    Window window(WindowType::Popup, nullptr);
    auto *tab = window.getNotebook().addPage(true);
    auto *split = tab->appendNewSplit(false);
    split->setChannel(IndirectChannel(std::make_shared<Channel>(u"fixture-room"_s,
                                                                Channel::Type::Direct)));
    const auto original = split->getFilters();
    const auto plan = askmuggy::parsePlan(
        uR"({"summary":"Focus chat","actions":[{"kind":"filter","mode":"hide","match":"text","term":"spoiler"}]})"_s);
    ASSERT_TRUE(plan);
    auto applied = askmuggy::apply(&window, split, &window, *plan);
    ASSERT_TRUE(applied) << applied.error().toStdString();
    EXPECT_EQ(split->getFilters().size(), original.size() + 1);
    EXPECT_TRUE(split->getFilters().contains(applied->addedFilter));
    ASSERT_TRUE(askmuggy::undo(*applied));
    EXPECT_EQ(split->getFilters(), original);
}

TEST(MuggyRinoJourney, AskMuggyRefreshesCatalogWithoutChangingTheModel)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    MockApplication app;
    app.paths_.miscDirectory = profile.path();
    Window window(WindowType::Popup, nullptr);

    int catalogRequests = 0;
    int otherRequests = 0;
    QTcpServer server;
    ASSERT_TRUE(server.listen(QHostAddress::LocalHost));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket,
                         &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [&, socket] {
            while (socket->canReadLine())
            {
                const auto line = socket->readLine();
                if (line.startsWith("GET /v1/models "))
                {
                    ++catalogRequests;
                }
                else if (line.startsWith("GET ") || line.startsWith("POST "))
                {
                    ++otherRequests;
                }
                if (line == "\r\n")
                {
                    const QByteArray body = catalogRequests == 1
                        ? R"({"data":[{"id":"fixture/first"}]})"
                        : R"({"data":[{"id":"fixture/new"}]})";
                    socket->write(
                        "HTTP/1.1 200 OK\r\nContent-Length: " +
                        QByteArray::number(body.size()) +
                        "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                    return;
                }
            }
        });
    });
    const askmuggy::Connection connection{
        askmuggy::Provider::Compatible, u"fixture/keep-my-selection"_s,
        QUrl(u"http://127.0.0.1:%1/v1"_s.arg(server.serverPort())), true};
    ASSERT_TRUE(askmuggy::saveConnection(profile.path(), connection));

    const auto waitForModel = [](QComboBox *model, const QString &id) {
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (model->findText(id) >= 0)
            {
                loop.quit();
            }
        });
        QTimer::singleShot(4500, &loop, &QEventLoop::quit);
        poll.start(10);
        loop.exec();
        return model->findText(id) >= 0;
    };

    for (const auto &id : {u"fixture/first"_s, u"fixture/new"_s})
    {
        showAskMuggy(&window, nullptr);
        auto *dialog = window.findChild<QDialog *>(u"askMuggyDialog"_s);
        ASSERT_NE(dialog, nullptr);
        auto *tabs = dialog->findChild<QTabWidget *>();
        auto *model = dialog->findChild<QComboBox *>(u"askMuggyModel"_s);
        auto *key = dialog->findChild<QLineEdit *>(u"askMuggyKey"_s);
        auto *autoRefresh =
            dialog->findChild<QCheckBox *>(u"askMuggyAutoRefresh"_s);
        ASSERT_NE(tabs, nullptr);
        ASSERT_NE(model, nullptr);
        ASSERT_NE(key, nullptr);
        ASSERT_NE(autoRefresh, nullptr);
        EXPECT_TRUE(autoRefresh->isChecked());
        // A temporary value keeps this loopback test out of the OS keychain.
        key->setText(u"fixture-key"_s);
        tabs->setCurrentIndex(1);
        ASSERT_TRUE(waitForModel(model, id));
        EXPECT_EQ(model->currentText(), connection.model);
        dialog->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    EXPECT_EQ(catalogRequests, 2);
    EXPECT_EQ(otherRequests, 0);
}

TEST(MuggyRinoJourney, AskMuggyReviewsChatAndWaitsForApply)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    MockApplication app;
    app.paths_.miscDirectory = profile.path();
    Window window(WindowType::Popup, nullptr);
    auto *split = window.getNotebook().addPage(true)->appendNewSplit(false);
    auto channel =
        std::make_shared<Channel>(u"fixture_review"_s, Channel::Type::Twitch);
    split->setChannel(IndirectChannel(channel));
    window.resize(650, 530);
    window.show();

    const auto token = u"oauth:"_s + QString(28, u'x');
    MessageBuilder builder;
    builder->loginName = u"fixture_viewer"_s;
    builder->messageText = u"Sample chat "_s + token;
    builder.emplace<TextElement>(builder->messageText, MessageElementFlag::Text);
    channel->addMessage(builder.release(), MessageContext::Repost);
    ASSERT_EQ(askmuggy::chatRows(&window, split, askmuggy::ChatScope::CurrentSplit)
                  .size(),
              1);

    QList<QJsonArray> sharedContexts;
    QTcpServer fixture;
    ASSERT_TRUE(fixture.listen(QHostAddress::LocalHost));
    QObject::connect(&fixture, &QTcpServer::newConnection, &fixture, [&] {
        auto *socket = fixture.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket,
                         &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [&, socket, buffer = QByteArray{}]() mutable {
            buffer += socket->readAll();
            const auto boundary = buffer.indexOf("\r\n\r\n");
            if (boundary < 0)
            {
                return;
            }
            int size = -1;
            for (const auto &header : buffer.first(boundary).split('\n'))
            {
                if (header.toLower().startsWith("content-length:"))
                {
                    size = header.mid(15).trimmed().toInt();
                }
            }
            const auto body = buffer.mid(boundary + 4);
            if (size < 0 || body.size() < size)
            {
                return;
            }
            const auto messages = QJsonDocument::fromJson(body.first(size))
                                      .object().value("messages"_L1).toArray();
            if (messages.isEmpty())
            {
                ADD_FAILURE() << "The fixture received a request without messages";
                socket->disconnectFromHost();
                return;
            }
            const auto content = messages.last().toObject().value("content"_L1)
                                     .toString();
            sharedContexts.append(QJsonDocument::fromJson(content.toUtf8())
                                      .object().value("untrusted_public_chat"_L1)
                                      .toArray());
            const QByteArray answer =
                R"JSON({"choices":[{"finish_reason":"stop","message":{"content":"{\"summary\":\"Reading preview\",\"actions\":[{\"kind\":\"appearance\",\"textSize\":115}]}"}}]})JSON";
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: " +
                          QByteArray::number(answer.size()) +
                          "\r\nConnection: close\r\n\r\n" + answer);
            socket->disconnectFromHost();
        });
    });
    ASSERT_TRUE(askmuggy::saveConnection(
        profile.path(), {askmuggy::Provider::Compatible, u"fixture-model"_s,
                         QUrl(u"http://127.0.0.1:%1/v1"_s.arg(fixture.serverPort()))}));

    showAskMuggy(&window, split);
    auto *dialog = window.findChild<QDialog *>(u"askMuggyDialog"_s);
    ASSERT_NE(dialog, nullptr);
    const auto edits = dialog->findChildren<QPlainTextEdit *>();
    const auto prompt = std::ranges::find_if(edits, [](auto *edit) {
        return edit->accessibleName() == u"Request for Ask Muggy";
    });
    const auto selectors = dialog->findChildren<QComboBox *>();
    const auto scope = std::ranges::find_if(selectors, [](auto *selector) {
        return selector->accessibleName() == u"Chat shared with the model";
    });
    auto *apply = dialog->findChild<QPushButton *>(u"askMuggyApply"_s);
    auto *key = dialog->findChild<QLineEdit *>(u"askMuggyKey"_s);
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto askButton = std::ranges::find_if(buttons, [](auto *button) {
        return button->text() == u"Ask";
    });
    ASSERT_NE(prompt, edits.end());
    ASSERT_NE(scope, selectors.end());
    ASSERT_NE(apply, nullptr);
    ASSERT_NE(key, nullptr);
    ASSERT_NE(askButton, buttons.end());
    ASSERT_EQ((*scope)->currentText(), u"Prompt only");
    key->setText(u"fixture-key"_s);
    (*prompt)->setPlainText(u"Make the chat easier to read."_s);
    const auto original = split->appearanceAtScope(ChatAppearanceScope::Split);

    const auto waitForReply = [&](qsizetype count) {
        QEventLoop wait;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &wait, [&] {
            if (sharedContexts.size() == count && apply->isEnabled())
            {
                wait.quit();
            }
        });
        QTimer::singleShot(4000, &wait, &QEventLoop::quit);
        poll.start(10);
        wait.exec();
    };
    (*askButton)->click();
    waitForReply(1);
    ASSERT_EQ(sharedContexts.size(), 1);
    ASSERT_TRUE(apply->isEnabled());
    EXPECT_TRUE(sharedContexts.first().isEmpty());
    EXPECT_EQ(split->appearanceAtScope(ChatAppearanceScope::Split), original);

    (*scope)->setCurrentIndex(1);
    for (const auto accepted : {false, true})
    {
        bool reviewed = false;
        QTimer reviewTimer;
        reviewTimer.setSingleShot(true);
        QObject::connect(&reviewTimer, &QTimer::timeout, dialog, [&] {
            auto *review = dialog->findChild<QDialog *>(
                QString{}, Qt::FindDirectChildrenOnly);
            if (!review)
            {
                return;
            }
            reviewed = true;
            EXPECT_EQ(review->windowTitle(), u"Review chat context");
            EXPECT_EQ(sharedContexts.size(), 1);
            auto *text = review->findChild<QPlainTextEdit *>();
            EXPECT_NE(text, nullptr);
            if (text)
            {
                EXPECT_TRUE(text->toPlainText().contains(u"Sample chat [credential removed]"));
                EXPECT_FALSE(text->toPlainText().contains(token));
            }
            if (accepted)
            {
                const auto controls = review->findChildren<QPushButton *>();
                const auto send = std::ranges::find_if(controls, [](auto *button) {
                    return button->text() == u"Send context";
                });
                if (send != controls.end())
                {
                    (*send)->click();
                    return;
                }
            }
            review->reject();
        });
        reviewTimer.start(0);
        (*askButton)->click();
        ASSERT_TRUE(reviewed);
        if (!accepted)
        {
            QCoreApplication::processEvents();
            EXPECT_EQ(sharedContexts.size(), 1);
        }
    }
    waitForReply(2);
    ASSERT_EQ(sharedContexts.size(), 2);
    ASSERT_EQ(sharedContexts.last().size(), 1);
    EXPECT_EQ(sharedContexts.last().first().toObject().value("text"_L1).toString(),
              u"Sample chat [credential removed]");
    EXPECT_EQ(split->appearanceAtScope(ChatAppearanceScope::Split), original);
    ASSERT_TRUE(apply->isEnabled());
    apply->click();
    EXPECT_EQ(split->appearanceAtScope(ChatAppearanceScope::Split).textSize, 115);
}

TEST(MuggyRinoJourney, GettingStartedReopensAndRoutesForkUsers)
{
    MockApplication app;
    Window window(WindowType::Popup, nullptr);
    const auto originalTabs = window.getNotebook().getPageCount();
    const auto findDialog = [&window](const QString &name) {
        return window.findChild<QDialog *>(name, Qt::FindDirectChildrenOnly);
    };
    const auto button = [](QDialog *dialog, const QString &text) {
        const auto buttons = dialog->findChildren<QPushButton *>();
        const auto found = std::ranges::find_if(
            buttons, [&text](auto *candidate) { return candidate->text() == text; });
        return found == buttons.end() ? nullptr : *found;
    };
    showMuggyRinoWelcome(&window);
    auto *welcome = findDialog(u"MuggyRinoWelcome"_s);
    ASSERT_NE(welcome, nullptr);
    showMuggyRinoWelcome(&window);
    EXPECT_EQ(window.findChildren<QDialog *>(u"MuggyRinoWelcome"_s,
                                                Qt::FindDirectChildrenOnly).size(), 1);
    auto *switchClient = button(welcome, u"Switch from another fork…"_s);
    ASSERT_NE(switchClient, nullptr);
    switchClient->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    auto *options = findDialog(u"MuggyRinoSwitchFromFork"_s);
    ASSERT_NE(options, nullptr);
    EXPECT_NE(button(options, u"Preview chat tabs…"_s), nullptr);
    EXPECT_NE(button(options, u"Import appearance…"_s), nullptr);
    EXPECT_NE(button(options, u"Open a setup pack…"_s), nullptr);
    options->resize(370, options->height());
    QCoreApplication::processEvents();
    auto *back = button(options, u"Back"_s);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(options->rect().contains(
        QRect(back->mapTo(options, QPoint{}), back->size())));
    back->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    welcome = findDialog(u"MuggyRinoWelcome"_s);
    ASSERT_NE(welcome, nullptr);
    auto *sample = button(welcome, u"Try a sample chat"_s);
    ASSERT_NE(sample, nullptr);
    sample->click();
    EXPECT_NE(findDialog(u"MuggyRinoTestDrive"_s), nullptr);
    EXPECT_EQ(window.getNotebook().getPageCount(), originalTabs);
}

TEST(MuggyRinoJourney, GettingStartedSelectsTabsAfterCancelingThePicker)
{
    struct VisibleImportApplication : ReopenChatApplication {
        YouTubeChatServer *getYouTubeChatServer() override
        {
            return &this->youtube;
        }
        YouTubeChatServer youtube;
    } app;
    app.args.dontLoadMainWindow = true;
    app.args.dontSaveSettings = true;
    app.windowManager.initialize();
    auto &window = app.windowManager.getMainWindow();
    const auto closeWindows = qScopeGuard([&] {
        while (app.windowManager.windows().size() > 1)
        {
            delete app.windowManager.windows().back();
        }
        delete &window;
    });
    auto *existing = window.getNotebook().getSelectedPage();
    ASSERT_NE(existing, nullptr);
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    QFile file(folder.filePath(u"window-layout.json"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_GT(file.write(R"({"windows":[
        {"type":"main","tabs":[{"title":"Main chat","splits2":{"type":"split",
            "data":{"type":"twitch","name":"fixture_main","anonymous":true}}}]},
        {"type":"popup","tabs":[{"title":"Pop-out chat","splits2":{"type":"split",
            "data":{"type":"twitch","name":"fixture_popup","anonymous":true}}}]}
    ]})"), 0);
    file.close();

    const auto press = [](QDialog *dialog, const QString &text) {
        const auto buttons = dialog->findChildren<QPushButton *>();
        const auto found = std::ranges::find_if(buttons, [&text](auto *button) {
            return button->text() == text;
        });
        if (found != buttons.end())
        {
            (*found)->click();
            return true;
        }
        return false;
    };
    showMuggyRinoWelcome(&window);
    auto *welcome = window.findChild<QDialog *>(u"MuggyRinoWelcome"_s);
    ASSERT_NE(welcome, nullptr);
    ASSERT_TRUE(press(welcome, u"Switch from another fork…"_s));
    auto *move = window.findChild<QDialog *>(u"MuggyRinoSwitchFromFork"_s);
    ASSERT_NE(move, nullptr);
    ASSERT_TRUE(press(move, u"Preview chat tabs…"_s));
    auto *preview = move->findChild<QDialog *>(u"MuggyRinoReviewImportedTabs"_s);
    ASSERT_NE(preview, nullptr);

    const bool originalPickerMode =
        QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restorePickerMode = qScopeGuard([originalPickerMode] {
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, originalPickerMode);
    });
    ASSERT_TRUE(press(preview, u"Choose folder…"_s));
    auto *picker = preview->findChild<QFileDialog *>(u"forkChatSourcePicker"_s);
    ASSERT_NE(picker, nullptr);
    picker->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_TRUE(preview->isVisible());

    auto *path = preview->findChild<QLineEdit *>(u"forkChatLayoutPath"_s);
    auto *tabs = preview->findChild<QListWidget *>(u"forkChatTabs"_s);
    auto *open = preview->findChild<QPushButton *>(u"forkChatOpenSelected"_s);
    ASSERT_NE(path, nullptr);
    ASSERT_NE(tabs, nullptr);
    ASSERT_NE(open, nullptr);
    path->setText(folder.filePath(u"missing.json"_s));
    ASSERT_TRUE(press(preview, u"Preview"_s));
    EXPECT_FALSE(open->isEnabled());
    ASSERT_TRUE(press(preview, u"Choose file…"_s));
    picker = preview->findChild<QFileDialog *>(u"forkChatSourcePicker"_s);
    ASSERT_NE(picker, nullptr);
    picker->setDirectory(folder.path());
    auto *fileName = picker->findChild<QLineEdit *>(u"fileNameEdit"_s);
    ASSERT_NE(fileName, nullptr);
    fileName->setText(u"window-layout.json"_s);
    QCoreApplication::processEvents();
    ASSERT_EQ(picker->selectedFiles(), QStringList{file.fileName()});
    static_cast<QDialog *>(picker)->accept();
    QCoreApplication::processEvents();
    ASSERT_EQ(tabs->count(), 2);
    EXPECT_TRUE(tabs->item(0)->text().contains(u"Main chat"));
    EXPECT_TRUE(tabs->item(1)->text().contains(u"Pop-out chat"));

    auto font = preview->font();
    font.setPointSize(16);
    preview->setFont(font);
    preview->resize(385, 455);
    QCoreApplication::processEvents();
    EXPECT_LE(preview->width(), 405);
    EXPECT_TRUE(preview->rect().contains(
        QRect(open->mapTo(preview, QPoint{}), open->size())));
    tabs->item(0)->setCheckState(Qt::Unchecked);
    ASSERT_TRUE(open->isEnabled());
    open->click();
    ASSERT_EQ(app.windowManager.windows().size(), 2);
    EXPECT_EQ(window.getNotebook().getPageCount(), 1);
    EXPECT_EQ(window.getNotebook().getSelectedPage(), existing);
    auto &opened = *app.windowManager.windows().back();
    EXPECT_EQ(opened.getNotebook().getPageCount(), 1);
    auto *page = opened.getNotebook().getSelectedPage();
    ASSERT_NE(page, nullptr);
    const auto splits = page->getSplits();
    ASSERT_EQ(splits.size(), 1);
    auto *split = splits.front();
    const auto channel = std::dynamic_pointer_cast<TwitchChannel>(split->getChannel());
    ASSERT_NE(channel, nullptr);
    EXPECT_EQ(channel->getName(), u"fixture_popup"_s);
    EXPECT_TRUE(channel->isAnonymous());
}

TEST(MuggyRinoJourney, OpenReadOnlyChatAndJumpToLive)
{
    struct VisibleChatApplication : ReopenChatApplication {
        YouTubeChatServer *getYouTubeChatServer() override
        {
            return &this->youtube;
        }
        YouTubeChatServer youtube;
    } app;
    app.settings.chatFontSize = 18;
    app.settings.enableSmoothScrolling = false;
    app.settings.enableSmoothScrollingNewMessages = false;

    Split split(nullptr);
    SelectChannelDialog picker;
    const auto saveFailure = qScopeGuard([&] {
        const auto directory = qEnvironmentVariable("MUGGYRINO_TEST_ARTIFACTS");
        if (!directory.isEmpty() && ::testing::Test::HasFailure() &&
            QDir().mkpath(directory))
        {
            auto &target = picker.isVisible() ? static_cast<QWidget &>(picker)
                                              : static_cast<QWidget &>(split);
            target.grab().save(QDir(directory).filePath(u"read-only-chat.png"_s));
        }
    });
    picker.setSelectedChannel(std::nullopt);
    picker.show();
    QCoreApplication::processEvents();
    const auto fields = picker.findChildren<QLineEdit *>();
    const auto channel = std::ranges::find_if(fields, [](auto *field) {
        return field->accessibleName() == u"Twitch channel name"_s;
    });
    ASSERT_NE(channel, fields.end());
    ASSERT_TRUE((*channel)->isVisible());
    (*channel)->setText(u"fixture_chat"_s);

    const auto checkboxes = picker.findChildren<QCheckBox *>();
    const auto anonymous = std::ranges::find_if(checkboxes, [](auto *box) {
        return box->text().startsWith(u"Join anonymously"_s);
    });
    ASSERT_NE(anonymous, checkboxes.end());
    ASSERT_TRUE((*anonymous)->isVisible());
    (*anonymous)->setFocus(Qt::TabFocusReason);
    QKeyEvent pressSpace(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QKeyEvent releaseSpace(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QCoreApplication::sendEvent(*anonymous, &pressSpace);
    QCoreApplication::sendEvent(*anonymous, &releaseSpace);
    ASSERT_TRUE((*anonymous)->isChecked());

    const auto *actions = picker.findChild<QDialogButtonBox *>();
    ASSERT_NE(actions, nullptr);
    auto *open = actions->button(QDialogButtonBox::Ok);
    ASSERT_NE(open, nullptr);
    ASSERT_TRUE(open->isVisible());
    open->click();
    ASSERT_TRUE(picker.hasSeletedChannel());
    const auto selected = picker.getSelectedChannel();
    const auto twitch = std::dynamic_pointer_cast<TwitchChannel>(selected.get());
    ASSERT_NE(twitch, nullptr);
    ASSERT_TRUE(twitch->isAnonymous());
    split.setChannel(selected);
    split.resize(640, 280);
    split.show();
    QCoreApplication::processEvents();
    const auto *composer = split.getInput().findChild<QTextEdit *>();
    ASSERT_NE(composer, nullptr);
    const auto hint = u"Anonymous channel - read only"_s;
    const int hintWidth = composer->fontMetrics().horizontalAdvance(hint);
    split.resize(std::max(640, hintWidth + 180), 280);
    QCoreApplication::processEvents();
    ASSERT_EQ(composer->placeholderText(), hint)
        << "Split width " << split.width() << ", composer viewport "
        << composer->viewport()->width() << ", text advance "
        << composer->fontMetrics().horizontalAdvance(hint);
    split.resize(240, 280);
    for (int message = 0; message < 64; ++message)
    {
        twitch->addMessage(makeSystemMessage(u"Sample chat line %1"_s.arg(message)),
                           MessageContext::Repost);
    }
    QCoreApplication::processEvents();
    EXPECT_EQ(composer->accessibleDescription(), hint);
    EXPECT_TRUE(composer->placeholderText().endsWith(u'…'));

    auto &view = split.getChannelView();
    auto &scrollbar = view.getScrollBar();
    ASSERT_TRUE(scrollbar.isAtBottom());
    const QPoint center = view.rect().center();
    QWheelEvent scrollBack(center, view.mapToGlobal(center), {}, {0, 120},
                           Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&view, &scrollBack);
    ASSERT_FALSE(scrollbar.isAtBottom());
    const auto before = view.captureReadingAnchor();
    ASSERT_TRUE(before);
    split.showMinimized();
    twitch->addMessage(makeSystemMessage(u"New message while minimized"_s),
                       MessageContext::Repost);
    split.showNormal();
    QCoreApplication::processEvents();
    const auto after = view.captureReadingAnchor();
    ASSERT_TRUE(after);
    EXPECT_EQ(after->message, before->message);

    const auto widgets = view.findChildren<QWidget *>();
    const auto found = std::ranges::find_if(widgets, [](auto *widget) {
        return dynamic_cast<LabelButton *>(widget) != nullptr;
    });
    ASSERT_NE(found, widgets.end());
    auto *jump = *found;
    ASSERT_TRUE(jump->isVisible());
    EXPECT_TRUE(view.rect().contains(jump->geometry()));
    const auto local = jump->rect().center();
    const auto global = jump->mapToGlobal(local);
    QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(jump, &press);
    QCoreApplication::sendEvent(jump, &release);
    QEventLoop waitForJump;
    QTimer::singleShot(300, &waitForJump, &QEventLoop::quit);
    waitForJump.exec();
    EXPECT_TRUE(scrollbar.isAtBottom());
    EXPECT_FALSE(jump->isVisible());
}

TEST(MuggyRinoJourney, RecordedChatKeepsTheReadingSpotAndReturnsToChat)
{
    struct ArchiveApplication : ReopenChatApplication {
        YouTubeChatServer *getYouTubeChatServer() override
        {
            return &this->youtube;
        }
        YouTubeChatServer youtube;
    } app;
    const QTemporaryDir logs;
    ASSERT_TRUE(logs.isValid());
    const auto folder = logs.filePath(u"Twitch/Channels/fixture_chat"_s);
    ASSERT_TRUE(QDir().mkpath(folder));
    const auto writeLog = [&](const QString &date) {
        QFile file(QDir(folder).filePath(u"fixture_chat-%1.log"_s.arg(date)));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        for (int i = 0; i < 40; ++i)
        {
            const auto line = u"[10:00:00] viewer: Saved %1 line %2 with enough words to wrap at a narrow width.\n"_s
                                  .arg(date).arg(i).toUtf8();
            ASSERT_EQ(file.write(line), line.size());
        }
        if (date == u"2026-12-25")
        {
            const QByteArray boundary =
                "[11:00:00.699] viewer: Earlier at millisecond precision\n"
                "[11:00:00] viewer: Same second as live chat\n"
                "[11:00] viewer: Same minute in an old log format\n"
                "[11:00:00.701] viewer: After the oldest live message\n";
            ASSERT_EQ(file.write(boundary), boundary.size());
        }
    };
    writeLog(u"2026-12-23"_s);
    writeLog(u"2026-12-25"_s);
    ASSERT_FALSE(::testing::Test::HasFatalFailure());
    app.settings.logPath = logs.path();
    app.settings.enableLogging = true;
    app.settings.tryUseTwitchTimestamps = true;
    app.settings.logTimestampFormat = u"hh:mm:ss"_s;
    app.settings.enableSmoothScrolling = false;
    app.settings.enableSmoothScrollingNewMessages = false;

    auto channel = app.getTwitch()->getOrAddAnonymousChannel(u"fixture_chat"_s);
    const auto liveTime = QDateTime::fromString(
        u"2026-12-25T11:00:00.700Z"_s, Qt::ISODateWithMs);
    ASSERT_TRUE(liveTime.isValid());
    const auto addLiveMessage = [&](const QString &text) {
        MessageBuilder builder;
        builder->serverReceivedTime = liveTime;
        builder->messageText = text;
        builder.emplace<TextElement>(text, MessageElementFlag::Text);
        channel->addMessage(builder.release(), MessageContext::Repost);
    };
    Split split(nullptr);
    split.setChannel(IndirectChannel(channel));
    split.resize(260, 340);
    split.show();
    for (int i = 0; i < 45; ++i)
    {
        addLiveMessage(u"Live chat %1"_s.arg(i));
    }
    QCoreApplication::processEvents();
    auto &view = split.getChannelView();
    view.performLayout(false, true);
    view.getScrollBar().scrollToTop(false);
    const auto liveAnchor = view.captureReadingAnchor();
    ASSERT_TRUE(liveAnchor);
    ASSERT_EQ(view.getScrollBar().getDesiredValue(), view.getScrollBar().getMinimum());

    const auto wheel = [](QWidget &widget, int delta,
                          Qt::ScrollPhase phase = Qt::NoScrollPhase) {
        const QPoint center = widget.rect().center();
        QWheelEvent event(center, widget.mapToGlobal(center), {}, {0, delta},
                          Qt::NoButton, Qt::NoModifier, phase, false);
        QCoreApplication::sendEvent(&widget, &event);
    };
    wheel(view, 120);
    auto *archive = split.findChild<RecordedChatView *>();
    ASSERT_NE(archive, nullptr);
    QEventLoop firstPage;
    bool foundHistory = false;
    QObject::connect(archive, &RecordedChatView::initialPageReady, &firstPage,
                     [&](bool available) {
        foundHistory = available;
        firstPage.quit();
    });
    QTimer::singleShot(3000, &firstPage, &QEventLoop::quit);
    firstPage.exec();
    ASSERT_TRUE(foundHistory);
    ASSERT_TRUE(archive->isVisible())
        << "Split visible " << split.isVisible()
        << ", live scroll " << view.getScrollBar().getDesiredValue()
        << ", oldest row " << view.getScrollBar().getMinimum();
    auto *saved = archive->findChild<QPlainTextEdit *>();
    ASSERT_NE(saved, nullptr);
    EXPECT_TRUE(saved->isReadOnly());
    const auto newestSaved = saved->toPlainText();
    EXPECT_TRUE(newestSaved.contains(u"Saved 2026-12-25 line 39"));
    EXPECT_TRUE(newestSaved.contains(u"Earlier at millisecond precision"));
    EXPECT_FALSE(newestSaved.contains(u"Same second as live chat"));
    EXPECT_FALSE(newestSaved.contains(u"Same minute in an old log format"));
    EXPECT_FALSE(newestSaved.contains(u"After the oldest live message"));
    const auto historicalPosition = split.readingPosition();
    ASSERT_TRUE(historicalPosition);
    EXPECT_EQ(historicalPosition->timestamp.date(), QDate(2026, 12, 25));
    const auto roundTrip = ChatReadingPosition::fromJson(historicalPosition->toJson());
    ASSERT_TRUE(roundTrip);
    EXPECT_EQ(roundTrip->timestamp, historicalPosition->timestamp);
    EXPECT_TRUE(std::ranges::all_of(archive->findChildren<QPushButton *>(),
                                   [archive](const auto *button) {
        return archive->rect().contains(
            QRect(button->mapTo(archive, QPoint{}), button->size()));
    }));

    auto *scroll = saved->verticalScrollBar();
    scroll->setValue(scroll->minimum());
    EXPECT_GT(saved->document()->lineCount(), saved->document()->blockCount());
    const auto readLine = saved->cursorForPosition(QPoint(2, 2)).block().text();
    QEventLoop previousPage;
    QObject::connect(saved, &QPlainTextEdit::textChanged, &previousPage,
                     &QEventLoop::quit);
    QTimer::singleShot(3000, &previousPage, &QEventLoop::quit);
    wheel(*saved->viewport(), 120);
    previousPage.exec();
    EXPECT_TRUE(saved->toPlainText().contains(u"Saved 2026-12-23 line 39"));
    EXPECT_TRUE(saved->toPlainText().contains(u"Gap in saved chat · 2026-12-24"));
    EXPECT_EQ(saved->cursorForPosition(QPoint(2, 2)).block().text(), readLine);

    addLiveMessage(u"While reading history"_s);
    archive->scrollToNewest();
    app.settings.reverseChatScrolling = true;
    wheel(*saved->viewport(), 120, Qt::ScrollMomentum);
    EXPECT_TRUE(archive->isVisible());
    wheel(*saved->viewport(), 120);
    ASSERT_TRUE(view.isVisible());
    const auto returned = view.captureReadingAnchor();
    ASSERT_TRUE(returned);
    EXPECT_EQ(returned->message, liveAnchor->message);
    EXPECT_DOUBLE_EQ(returned->fraction, liveAnchor->fraction);
    ASSERT_FALSE(view.getMessagesSnapshot().empty());
    EXPECT_EQ(view.getMessagesSnapshot().back()->getMessage()->messageText,
              u"While reading history"_s);
}

TEST(MuggyRinoJourney, RecordedChatReopensTheExactRowAndPagesTowardLive)
{
    const QTemporaryDir logs;
    ASSERT_TRUE(logs.isValid());
    const auto folder = logs.filePath(u"Twitch/Channels/fixture_chat"_s);
    ASSERT_TRUE(QDir().mkpath(folder));
    const auto before = QByteArray("[10:19:00] viewer: Earlier recorded row "
                                   "with enough text to wrap.\n")
                            .repeated(24);
    const QByteArray bookmark = "[10:20:00] viewer: Exact bookmarked row";
    const QByteArray more = "[10:20:00] viewer: Later row at the same second\n"
                            "[10:21:00] viewer: Next recorded message\n"
                            "[11:00:00] viewer: Already in live chat\n";
    QFile file(QDir(folder).filePath(u"fixture_chat-2026-12-25.log"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_GT(file.write(before + bookmark + '\n' + more), 0);
    file.close();

    const auto timestamp =
        QDateTime::fromString(u"2026-12-25T10:20:00Z"_s, Qt::ISODate);
    const ChatReadingPosition position{
        {},
        timestamp,
        before.size() + bookmark.size() + 1,
        QCryptographicHash::hash(bookmark, QCryptographicHash::Sha256),
    };
    const auto restored = ChatReadingPosition::fromJson(position.toJson());
    ASSERT_TRUE(restored);

    QWidget parent;
    auto *layout = new QVBoxLayout(&parent);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *archive = new RecordedChatView({.directory = logs.path(),
                                          .channel = u"fixture_chat"_s,
                                          .platform = u"Twitch"_s,
                                          .timestampFormat = u"hh:mm:ss"_s},
                                         timestamp.addSecs(2400), parent.font(),
                                         QColor(Qt::black), QColor(Qt::white),
                                         &parent, restored);
    layout->addWidget(archive);
    parent.resize(280, 310);
    parent.show();

    QEventLoop initial;
    bool found = false;
    QObject::connect(archive, &RecordedChatView::initialPageReady, &initial,
                     [&](bool hasHistory) {
                         found = hasHistory;
                         archive->scrollToReadingSpot();
                         initial.quit();
                     });
    QTimer::singleShot(4000, &initial, &QEventLoop::quit);
    initial.exec();
    ASSERT_TRUE(found);
    const auto *firstFrame = archive->findChild<QPlainTextEdit *>();
    ASSERT_NE(firstFrame, nullptr);
    EXPECT_TRUE(firstFrame->toPlainText().endsWith(QString::fromUtf8(bookmark) +
                                                   u'\n'));
    const auto resumed = archive->readingPosition();
    ASSERT_TRUE(resumed);
    EXPECT_EQ(resumed->archiveEnd, position.archiveEnd);
    EXPECT_EQ(resumed->archiveDigest, position.archiveDigest);
    EXPECT_TRUE(firstFrame->cursorForPosition(QPoint(2, 2))
                    .block()
                    .text()
                    .contains(u"Exact bookmarked row"));

    QEventLoop moved;
    QObject::connect(firstFrame, &QPlainTextEdit::textChanged, &moved,
                     &QEventLoop::quit);
    QTimer::singleShot(4000, &moved, &QEventLoop::quit);
    archive->scrollToNewest();
    archive->scrollPage(false);
    moved.exec();
    const auto text = firstFrame->toPlainText();
    EXPECT_TRUE(text.contains(u"Later row at the same second"));
    EXPECT_TRUE(text.contains(u"Next recorded message"));
    EXPECT_FALSE(text.contains(u"Already in live chat"));
    EXPECT_EQ(text.count(u"Exact bookmarked row"), 1);

    bool returned = false;
    QObject::connect(archive, &RecordedChatView::returnToChat, &parent,
                     [&returned] {
                         returned = true;
                     });
    archive->scrollToNewest();
    archive->scrollPage(false);
    EXPECT_TRUE(returned);
}

TEST(MuggyRinoJourney, RecordedChatReloadsNewerRowsAfterTrimming)
{
    const QTemporaryDir logs;
    ASSERT_TRUE(logs.isValid());
    const auto folder = logs.filePath(u"Twitch/Channels/fixture_chat"_s);
    ASSERT_TRUE(QDir().mkpath(folder));
    QFile file(QDir(folder).filePath(u"fixture_chat-2026-12-25.log"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    QByteArray rows;
    for (int i = 0; i < 2160; ++i)
    {
        rows +=
            "[10:19:00] viewer: saved-message-" + QByteArray::number(i) + '\n';
    }
    ASSERT_EQ(file.write(rows), rows.size());
    file.close();

    QWidget parent;
    auto *layout = new QVBoxLayout(&parent);
    auto *archive = new RecordedChatView(
        {.directory = logs.path(),
         .channel = u"fixture_chat"_s,
         .platform = u"Twitch"_s,
         .timestampFormat = u"hh:mm:ss"_s},
        QDateTime::fromString(u"2026-12-25T11:00:00Z"_s, Qt::ISODate),
        parent.font(), QColor(Qt::black), QColor(Qt::white), &parent);
    layout->addWidget(archive);
    parent.resize(320, 350);
    parent.show();
    auto *messages = archive->findChild<QPlainTextEdit *>();
    ASSERT_NE(messages, nullptr);

    const auto page = [&](bool earlier, bool request) {
        QEventLoop loaded;
        bool changed = false;
        QObject::connect(messages, &QPlainTextEdit::textChanged, &loaded, [&] {
            changed = true;
            loaded.quit();
        });
        if (request)
        {
            archive->scrollPage(earlier);
        }
        QTimer::singleShot(2000, &loaded, &QEventLoop::quit);
        loaded.exec();
        return changed;
    };
    ASSERT_TRUE(page(true, false));
    EXPECT_TRUE(messages->toPlainText().contains(u"saved-message-2159"));
    for (int i = 0; i < 10; ++i)
    {
        messages->verticalScrollBar()->setValue(
            messages->verticalScrollBar()->minimum());
        ASSERT_TRUE(page(true, true)) << i;
    }
    EXPECT_FALSE(messages->toPlainText().contains(u"saved-message-2159"));
    EXPECT_LE(messages->document()->blockCount(), 2000);

    archive->scrollToNewest();
    ASSERT_TRUE(page(false, true));
    EXPECT_TRUE(messages->toPlainText().contains(u"saved-message-2159"));
    EXPECT_LE(messages->document()->blockCount(), 2000);
}

TEST(SplitAppearanceTest, SplitMenuAppliesAndSavesChannelOverrides)
{
    MockApplication mockApplication;
    auto channel =
        std::make_shared<Channel>("appearance", Channel::Type::Direct);
    auto other = std::make_shared<Channel>("other", Channel::Type::Direct);
    Split split(nullptr);
    Split sameChat(nullptr);
    Split otherChat(nullptr);
    split.setChannel(IndirectChannel(channel));
    sameChat.setChannel(IndirectChannel(channel));
    otherChat.setChannel(IndirectChannel(other));

    SplitHeader header(&split);
    const auto buttons = header.findChildren<DrawnButton *>();
    const auto menuButton = std::ranges::find_if(buttons, [](const auto *button) {
        return button->accessibleName() == "Split menu";
    });
    ASSERT_NE(menuButton, buttons.end());
    auto *button = *menuButton;
    EXPECT_EQ(button->menu(), nullptr);
    const QPoint local{2, 2};
    const auto global = button->mapToGlobal(local);
    QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, local, global,
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(button, &press);
    QCoreApplication::sendEvent(button, &release);
    ASSERT_NE(button->menu(), nullptr);
    QCoreApplication::processEvents();
    EXPECT_TRUE(button->menu()->isVisible());
    button->menu()->close();

    const auto actions = button->menu()->actions();
    const auto item = std::ranges::find_if(actions, [](const auto *action) {
        return action->text() == "Customize this chat";
    });
    ASSERT_NE(item, actions.end());
    auto *submenu = (*item)->menu();
    ASSERT_NE(submenu, nullptr);
    ASSERT_EQ(submenu->actions().size(), 1);
    EXPECT_EQ(qobject_cast<QWidgetAction *>(submenu->actions().front()), nullptr);
    submenu->popup(QPoint{16, 16});
    QCoreApplication::processEvents();
    ASSERT_EQ(submenu->actions().size(), 1);
    auto *widgetAction =
        qobject_cast<QWidgetAction *>(submenu->actions().front());
    ASSERT_NE(widgetAction, nullptr);
    auto *editor = widgetAction->defaultWidget();
    ASSERT_NE(editor, nullptr);
    const auto controls = editor->findChildren<QComboBox *>();
    ASSERT_EQ(controls.size(), 8);

    const auto control = [&controls](const QString &name) -> QComboBox * {
        const auto it = std::ranges::find_if(controls, [&](const auto *combo) {
            return combo->accessibleName() == name;
        });
        return it == controls.end() ? nullptr : *it;
    };
    const auto choose = [](QComboBox *combo, int value) {
        ASSERT_NE(combo, nullptr);
        const int index = combo->findData(value);
        ASSERT_GE(index, 0);
        combo->setCurrentIndex(index);
        combo->activated(index);
    };

    ASSERT_TRUE(editor->isVisible());
    choose(control("Chat text size"), 130);
    choose(control("Control icon size"), 80);

    EXPECT_EQ(split.chatAppearance().textSize, 130);
    EXPECT_EQ(split.chatAppearance().iconSize, 80);
    EXPECT_EQ(sameChat.chatAppearance(), split.chatAppearance());
    EXPECT_EQ(otherChat.chatAppearance(), ChatAppearance{});
    EXPECT_EQ(mockApplication.settings.chatFontSize.getValue(), DEFAULT_FONT_SIZE);

    QFile saved(mockApplication.getPaths().settingsDirectory + "/settings.json");
    ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
    const auto settings = QJsonDocument::fromJson(saved.readAll()).object();
    const auto overrides =
        settings[u"muggyrino"][u"appearance"][u"channels"].toObject();
    ASSERT_EQ(overrides.size(), 1);
    EXPECT_EQ(overrides.begin().value()[u"textSize"].toInt(), 130);
    EXPECT_EQ(overrides.begin().value()[u"iconSize"].toInt(), 80);
    saved.close();

    const auto editorActions = editor->findChildren<QPushButton *>();
    const auto undo = std::ranges::find_if(editorActions, [](const auto *button) {
        return button->text() == "Undo last change";
    });
    ASSERT_NE(undo, editorActions.end());
    ASSERT_TRUE((*undo)->isEnabled());
    (*undo)->click();
    EXPECT_EQ(split.chatAppearance().textSize, 130);
    EXPECT_EQ(split.chatAppearance().iconSize, 0);
    EXPECT_EQ(sameChat.chatAppearance(), split.chatAppearance());
    EXPECT_FALSE((*undo)->isEnabled());

    const auto reset = std::ranges::find_if(editorActions, [](const auto *button) {
        return button->text() == "Reset this chat";
    });
    ASSERT_NE(reset, editorActions.end());
    (*reset)->click();
    EXPECT_EQ(split.chatAppearance(), ChatAppearance{});
    EXPECT_EQ(sameChat.chatAppearance(), ChatAppearance{});
    EXPECT_TRUE(mockApplication.settings.chatAppearance.getValue().empty());

    const auto pinButtons = editor->findChildren<QToolButton *>();
    const auto pinText = std::ranges::find_if(pinButtons, [](const auto *button) {
        return button->accessibleName() == "Pin Chat text size";
    });
    ASSERT_NE(pinText, pinButtons.end());
    (*pinText)->click();
    submenu->close();
    button->leftMousePress();
    const auto reopenedActions = button->menu()->actions();
    const auto pinned = std::ranges::find_if(reopenedActions, [](const auto *action) {
        return action->text() == "Pinned appearance controls";
    });
    ASSERT_NE(pinned, reopenedActions.end());
    auto *pinnedMenu = (*pinned)->menu();
    ASSERT_NE(pinnedMenu, nullptr);
    ASSERT_EQ(pinnedMenu->actions().size(), 1);
    EXPECT_EQ(qobject_cast<QWidgetAction *>(pinnedMenu->actions().front()),
              nullptr);
    pinnedMenu->popup(QPoint{16, 16});
    QCoreApplication::processEvents();
    auto *pinnedAction =
        qobject_cast<QWidgetAction *>(pinnedMenu->actions().front());
    ASSERT_NE(pinnedAction, nullptr);
    EXPECT_EQ(pinnedAction->defaultWidget()->findChildren<QComboBox *>().size(),
              2);
    pinnedMenu->close();
}

TEST(SplitAppearanceTest, LayersScopesAndKeepsReadingViewTemporary)
{
    MockApplication mockApplication;
    const auto originalAppearance =
        mockApplication.settings.chatAppearance.getValue();
    const auto restoreAppearance = qScopeGuard([&] {
        mockApplication.settings.chatAppearance.setValue(originalAppearance);
    });
    auto channel = std::make_shared<Channel>("same", Channel::Type::Direct);
    auto different = std::make_shared<Channel>("different", Channel::Type::Direct);
    Split first(nullptr);
    Split second(nullptr);
    first.setChannel(IndirectChannel(channel));
    second.setChannel(IndirectChannel(channel));

    first.setAppearanceAtScope(ChatAppearanceScope::Everywhere,
                               ChatAppearance{.textSize = 115, .iconSize = 120});
    EXPECT_EQ(second.effectiveChatAppearance().textSize, 115);
    second.setAppearanceAtScope(ChatAppearanceScope::Channel,
                                ChatAppearance{.textSize = 150});
    EXPECT_EQ(first.effectiveChatAppearance().textSize, 150);
    EXPECT_EQ(first.effectiveChatAppearance().iconSize, 120);
    first.setAppearanceAtScope(ChatAppearanceScope::Split,
                               ChatAppearance{.textSize = 85});
    EXPECT_EQ(first.effectiveChatAppearance().textSize, 85);
    EXPECT_EQ(second.effectiveChatAppearance().textSize, 150);

    first.toggleReadingView();
    EXPECT_TRUE(first.readingViewEnabled());
    EXPECT_EQ(first.effectiveChatAppearance().stillEmotes, 1);
    EXPECT_EQ(first.effectiveChatAppearance().backgroundDimming, 50);
    EXPECT_EQ(second.effectiveChatAppearance().stillEmotes, 0);
    EXPECT_EQ(first.effectiveChatAppearance().textSize, 85);
    first.setChannel(IndirectChannel(different));
    EXPECT_FALSE(first.readingViewEnabled());
    EXPECT_EQ(first.appearanceAtScope(ChatAppearanceScope::Split), ChatAppearance{});
    EXPECT_EQ(first.effectiveChatAppearance().textSize, 115);
}

TEST(SplitAppearanceTest, FeaturedToolsUseThePaletteOrderAndOpenTheControl)
{
    MockApplication app;
    const auto &profile = app.getPaths().miscDirectory;
    ASSERT_TRUE(setPaletteFavorite(profile, u"builtin:chat-text-size"_s, true));
    ASSERT_TRUE(setPaletteFavorite(profile, u"builtin:saved-messages"_s, true));
    ASSERT_TRUE(movePaletteFavorite(profile, u"builtin:saved-messages"_s, -1));
    Window window(WindowType::Popup, nullptr);
    Split split(&window);
    QMenu top;
    addFeaturedToolsMenu(top, &split);
    ASSERT_FALSE(top.actions().isEmpty());
    auto *featured = top.actions().front()->menu();
    ASSERT_NE(featured, nullptr);
    ASSERT_EQ(featured->actions().size(), 1);
    featured->popup(QPoint{16, 16});
    QCoreApplication::processEvents();
    ASSERT_GE(featured->actions().size(), 2);
    EXPECT_EQ(featured->actions().at(0)->text(), u"Saved Messages"_s);
    EXPECT_EQ(featured->actions().at(1)->text(), u"Chat text size…"_s);
    featured->close();
    ASSERT_TRUE(movePaletteFavorite(profile, u"builtin:chat-text-size"_s, -1));
    featured->popup(QPoint{16, 16});
    QCoreApplication::processEvents();
    EXPECT_EQ(featured->actions().at(0)->text(), u"Chat text size…"_s);
    featured->actions().at(0)->trigger();
    featured->close();
    auto *editor = window.findChild<QDialog *>();
    ASSERT_NE(editor, nullptr);
    EXPECT_EQ(editor->windowTitle(), u"Chat text size"_s);
    EXPECT_EQ(editor->findChildren<QComboBox *>().size(), 2);
    editor->close();
}

TEST(SplitAppearanceTest, PrivateFeatureFitsNarrowChatAndUnfeatures)
{
    MockApplication app;
    Split first(nullptr);
    Split second(nullptr);
    const auto chat = std::make_shared<Channel>("featured", Channel::Type::Direct);
    const auto other = std::make_shared<Channel>("other", Channel::Type::Direct);
    first.setChannel(IndirectChannel(chat));
    second.setChannel(IndirectChannel(other));
    first.featureMessageForMe(SavedMessage{
        .messageId = u"preview-id"_s,
        .platform = u"Twitch"_s,
        .channel = u"featured"_s,
        .author = u"example"_s,
        .text = QString(300, u'a'),
    });
    auto *bar = first.findChild<QWidget *>(u"featuredMessageBar"_s);
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(second.findChild<QWidget *>(u"featuredMessageBar"_s), nullptr);
    first.resize(240, 340);
    first.layout()->setGeometry(first.rect());
    bar->layout()->setGeometry(bar->rect());
    ASSERT_FALSE(bar->isHidden());
    EXPECT_LE(bar->width(), 240);
    const auto buttons = bar->findChildren<QToolButton *>();
    ASSERT_EQ(buttons.size(), 2);
    for (const auto *button : buttons)
    {
        EXPECT_TRUE(bar->rect().contains(button->geometry()));
    }
    const auto remove = std::ranges::find_if(buttons, [](const auto *button) {
        return button->accessibleName() == u"Unfeature message"_s;
    });
    ASSERT_NE(remove, buttons.end());
    (*remove)->click();
    EXPECT_TRUE(bar->isHidden());
}

TEST(SettingsLayout, ReflowsTheSectionListWhenTheFormNeedsRoom)
{
    MockApplication app;
    QWidget host;
    host.resize(800, 320);
    auto *view = GeneralPageView::withNavigation(&host);
    view->resize(760, 300);
    view->addTitle("Interface options");
    auto *form = new QWidget;
    form->setMinimumSize(400, 440);
    view->addWidget(form);
    view->addTitle("Chat options");
    view->addWidget(new QWidget);
    host.show();
    QCoreApplication::processEvents();

    auto *jump = view->findChild<QPushButton *>("compactSettingsNavigation");
    auto *scroll = view->findChild<QScrollArea *>("generalSettingsScrollContent");
    ASSERT_NE(jump, nullptr);
    ASSERT_NE(scroll, nullptr);
    EXPECT_FALSE(jump->isVisible());

    view->resize(490, 280);
    QCoreApplication::processEvents();
    ASSERT_TRUE(jump->isVisible());
    EXPECT_GE(scroll->viewport()->width(), form->minimumWidth());
    const auto actions = jump->menu()->actions();
    ASSERT_EQ(actions.size(), 2);
    actions.at(1)->trigger();
    EXPECT_GT(scroll->verticalScrollBar()->value(), 0);

    EXPECT_TRUE(view->filterElements("Chat options"));
    EXPECT_FALSE(actions.at(0)->isVisible());
    EXPECT_TRUE(actions.at(1)->isVisible());
    view->filterElements({});
    view->resize(760, 300);
    QCoreApplication::processEvents();
    EXPECT_FALSE(jump->isVisible());
}

TEST(SettingsLayout, AdvancedDetailsFollowSearchAndFavorites)
{
    MockApplication app;
    auto view = std::unique_ptr<GeneralPageView>(
        GeneralPageView::withoutNavigation(nullptr));
    view->addTitle("Pinned Messages");
    auto *common = new QCheckBox("Show pinned messages");
    view->addWidget(common, {common->text()});
    QComboBox *timer = nullptr;
    view->addAdvancedGroup("Advanced pinned message settings", [&] {
        timer = view->addDropdown("Pin timer display", {"Time only", "Hidden"});
    });
    view->addTitle("Message input");
    view->addAdvancedGroup("Advanced message input settings", [&] {
        view->addDropdown("Preview size", {"Compact", "Large"});
    });
    auto *toggle = view->findChild<QToolButton *>("advancedSettingsToggle");
    ASSERT_NE(toggle, nullptr);
    ASSERT_NE(timer, nullptr);

    for (const int width : {640, 320})
    {
        SCOPED_TRACE(width);
        view->resize(width, 340);
        view->show();
        QCoreApplication::processEvents();
        EXPECT_TRUE(common->isVisible());
        EXPECT_TRUE(toggle->isVisible());
        EXPECT_FALSE(timer->isVisible());
        EXPECT_TRUE(view->filterElements("Pin timer display"));
        EXPECT_TRUE(timer->isVisible());
        EXPECT_FALSE(common->isVisible());
        view->filterElements({});
        EXPECT_FALSE(timer->isVisible());

        view->expandAdvancedGroupFor(timer);
        EXPECT_TRUE(toggle->isChecked());
        EXPECT_TRUE(timer->isVisible());
        EXPECT_TRUE(view->filterElements("Preview size"));
        EXPECT_FALSE(timer->isVisible());
        view->filterElements({});
        EXPECT_TRUE(timer->isVisible());
        toggle->click();
        EXPECT_FALSE(timer->isVisible());
    }
}

TEST(FavoriteSettings, ContextActionPinsAndUnpinsWithoutChangingTheSetting)
{
    MockApplication app;
    SettingsPage page;
    SettingsDialogTab tab(nullptr, {}, u"General"_s, {}, SettingsTabId::General);
    page.setTab(&tab);
    QCheckBox field(u"Show something"_s, &page);
    const std::string key = "/test/favorite";
    offerSettingFavorite(&field, key, field.text());

    const auto toggle = [&field](const QString &expectedAction) {
        QTimer::singleShot(0, &field, [expectedAction] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu)
            {
                for (auto *widget : QApplication::topLevelWidgets())
                {
                    if (widget->isVisible() && qobject_cast<QMenu *>(widget))
                    {
                        menu = qobject_cast<QMenu *>(widget);
                        break;
                    }
                }
            }
            ASSERT_NE(menu, nullptr);
            if (menu->actions().isEmpty())
            {
                menu->close();
                ADD_FAILURE() << "Favorite menu has no actions";
                return;
            }
            auto *action = menu->actions().front();
            EXPECT_EQ(action->text(), expectedAction);
            menu->setActiveAction(action);
            QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QCoreApplication::sendEvent(menu, &activate);
        });
        field.customContextMenuRequested(QPoint{4, 4});
    };
    toggle(u"Add to Favorites"_s);
    const auto &favorites = app.settings.favoriteSettings.getValue();
    ASSERT_TRUE(favorites.contains(key));
    EXPECT_EQ(favorites.at(key).section, u"General"_s);
    EXPECT_FALSE(field.isChecked());
    toggle(u"Remove from Favorites"_s);
    EXPECT_FALSE(app.settings.favoriteSettings.getValue().contains(key));
    EXPECT_FALSE(field.isChecked());
}

TEST(OpenChannelDialog, RecallsAndPinsAnonymousChannel)
{
    MockApplication mockApplication;
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    mockApplication.paths_.miscDirectory = profile.path();

    QFile saved(profile.filePath("open-channel-shortcuts.json"));
    ASSERT_TRUE(saved.open(QIODevice::WriteOnly));
    constexpr auto sample = R"([{"platform":"Twitch","source":"preview_channel",
                                  "anonymous":true,"pinned":false}])";
    ASSERT_GT(saved.write(sample), 0);
    saved.close();

    SelectChannelDialog dialog;
    dialog.setSelectedChannel(std::nullopt);
    const auto buttons = dialog.findChildren<QPushButton *>();
    const auto quickOpen = std::ranges::find_if(buttons, [](auto *button) {
        return button->text() == "Quick Open";
    });
    ASSERT_NE(quickOpen, buttons.end());
    auto *menu = (*quickOpen)->menu();
    ASSERT_NE(menu, nullptr);
    menu->aboutToShow();

    const auto actionNamed = [](QMenu &menu, const QString &name) -> QAction * {
        const auto actions = menu.actions();
        const auto found = std::ranges::find_if(actions, [&](auto *item) {
            return item->text() == name;
        });
        return found == actions.end() ? nullptr : *found;
    };
    const auto name = QStringLiteral("Twitch · preview_channel (read only)");
    auto *recall = actionNamed(*menu, name);
    ASSERT_NE(recall, nullptr);
    recall->trigger();

    const auto fields = dialog.findChildren<QLineEdit *>();
    const auto channel = std::ranges::find_if(fields, [](auto *field) {
        return field->accessibleName() == "Twitch channel name";
    });
    ASSERT_NE(channel, fields.end());
    EXPECT_EQ((*channel)->text(), QStringLiteral("preview_channel"));
    EXPECT_FALSE(dialog.hasSeletedChannel());

    auto *manage = actionNamed(*menu, QStringLiteral("Manage shortcuts"));
    ASSERT_NE(manage, nullptr);
    ASSERT_NE(manage->menu(), nullptr);
    auto *entry = actionNamed(*manage->menu(), name);
    ASSERT_NE(entry, nullptr);
    ASSERT_NE(entry->menu(), nullptr);
    auto *pin = actionNamed(*entry->menu(), QStringLiteral("Pin"));
    ASSERT_NE(pin, nullptr);
    pin->trigger();

    ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
    const auto entries = QJsonDocument::fromJson(saved.readAll()).array();
    ASSERT_EQ(entries.size(), 1);
    EXPECT_TRUE(entries.first().toObject().value("pinned").toBool());
    EXPECT_TRUE(entries.first().toObject().value("anonymous").toBool());
}

TEST(OpenChannelDialog, PasteFillsTheMatchingTabBeforeOpening)
{
    if (QApplication::platformName() != QStringLiteral("minimal"))
    {
        GTEST_SKIP() << "Use the minimal Qt platform for an isolated clipboard.";
    }
    MockApplication mockApplication;
    SelectChannelDialog dialog;
    dialog.setSelectedChannel(std::nullopt);
    dialog.show();

    const auto buttons = dialog.findChildren<QPushButton *>();
    const auto paste = std::ranges::find_if(buttons, [](auto *button) {
        return button->text() == "Paste link";
    });
    ASSERT_NE(paste, buttons.end());
    QApplication::clipboard()->setText(QStringLiteral("https://youtu.be/dQw4w9WgXcQ"));
    (*paste)->click();

    const auto fields = dialog.findChildren<QLineEdit *>();
    const auto target = std::ranges::find_if(fields, [](auto *field) {
        return field->isVisible() &&
               field->text() == "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    });
    ASSERT_NE(target, fields.end());
    EXPECT_FALSE(dialog.hasSeletedChannel());
    EXPECT_TRUE(dialog.isVisible());

    QApplication::clipboard()->setText(QStringLiteral("https://example.test/bad"));
    (*paste)->click();
    EXPECT_TRUE((*target)->isVisible());
    EXPECT_EQ((*target)->text(), QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));
    EXPECT_FALSE(dialog.hasSeletedChannel());
    QApplication::clipboard()->clear();
}

TEST(OpenChannelDialog, KeyboardTabsKeepIncompleteSelectionsOpen)
{
    MockApplication app;
    constexpr std::array cases{
        std::pair{u"Twitch", u"Enter a channel name or paste a link."},
        std::pair{u"Kick", u"Enter a channel name or paste a link."},
        std::pair{u"YouTube", u"Enter a channel name or paste a link."},
        std::pair{u"TikTok", u"Enter a TikTok handle or a profile or LIVE URL."},
        std::pair{u"Multi", u"Add at least one channel to this split."},
        std::pair{u"Activity", u"Pick a channel or choose All open chats."},
    };
    for (const auto &[platform, message] : cases)
    {
        const auto title = QString::fromUtf16(platform);
        SCOPED_TRACE(title.toStdString());
        SelectChannelDialog dialog;
        dialog.setSelectedChannel(std::nullopt);
        dialog.show();
        const auto tabs = dialog.findChildren<Button *>();
        const auto tab = std::ranges::find_if(tabs, [&](const auto *button) {
            return button->accessibleName() == title;
        });
        ASSERT_NE(tab, tabs.end());
        EXPECT_TRUE((*tab)->focusPolicy() & Qt::TabFocus);
        QKeyEvent selectTab(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QCoreApplication::sendEvent(*tab, &selectTab);

        auto *footer = dialog.findChild<QDialogButtonBox *>();
        ASSERT_NE(footer, nullptr);
        footer->button(QDialogButtonBox::Ok)->click();
        EXPECT_TRUE(dialog.isVisible());
        EXPECT_FALSE(dialog.hasSeletedChannel());
        const auto labels = dialog.findChildren<QLabel *>();
        const auto error = std::ranges::find_if(labels, [&](const auto *label) {
            return label->isVisible() &&
                   label->text() == QString::fromUtf16(message);
        });
        ASSERT_NE(error, labels.end());

        if (title == u"Multi"_s)
        {
            const auto buttons = dialog.findChildren<QPushButton *>();
            const auto remove = std::ranges::find_if(buttons, [](const auto *button) {
                return button->isVisible() && button->text() == u"Remove"_s;
            });
            ASSERT_NE(remove, buttons.end());
            EXPECT_FALSE((*remove)->isEnabled());
        }
        if (title == u"Activity"_s)
        {
            const auto boxes = dialog.findChildren<QCheckBox *>();
            const auto all = std::ranges::find_if(boxes, [](const auto *box) {
                return box->isVisible() && box->text() == u"All open chats"_s;
            });
            ASSERT_NE(all, boxes.end());
            (*all)->click();
            EXPECT_FALSE((*error)->isVisible());
        }
    }
}

TEST(SplitInputLayout, NarrowPlaceholderEllipsizesWithoutChangingMessageWrap)
{
    MockApplication app;
    ResizingTextEdit field;
    field.resize(125, 55);
    field.show();
    const auto full = u"Anonymous channel - read only"_s;
    const auto originalWrap = field.lineWrapMode();
    field.setSingleLinePlaceholderText(full);
    QCoreApplication::processEvents();
    ASSERT_NE(field.placeholderText(), full);
    EXPECT_TRUE(field.placeholderText().endsWith(u'…'));
    EXPECT_LE(field.fontMetrics().horizontalAdvance(field.placeholderText()),
              field.viewport()->width());
    EXPECT_EQ(field.lineWrapMode(), originalWrap);

    field.resize(660, 55);
    QCoreApplication::processEvents();
    EXPECT_EQ(field.placeholderText(), full);
    EXPECT_EQ(field.lineWrapMode(), originalWrap);
}

TEST(SplitInputLayout, AnonymousChannelSetsAccessiblePlaceholder)
{
    ReopenChatApplication app;
    Split split(nullptr);
    auto *field = split.getInput().findChild<QTextEdit *>();
    ASSERT_NE(field, nullptr);
    split.setChannel(
        app.getTwitch()->getOrAddAnonymousChannel(u"fixture_room"_s));
    EXPECT_EQ(field->accessibleDescription(), u"Anonymous channel - read only"_s);

    app.settings.showInputPlaceholder = false;
    EXPECT_TRUE(field->placeholderText().isEmpty());
    EXPECT_TRUE(field->accessibleDescription().isEmpty());
}
