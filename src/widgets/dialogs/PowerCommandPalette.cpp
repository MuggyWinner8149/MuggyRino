// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/PowerCommandPalette.hpp"
#include "widgets/dialogs/AskMuggyDialog.hpp"
#include "widgets/dialogs/ChatMessageStyleDialog.hpp"
#include "widgets/dialogs/TwitchPowerUpCardsDialog.hpp"

#include "Application.hpp"
#include "common/Literals.hpp"
#include "controllers/hotkeys/Hotkey.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/AskMuggy.hpp"
#include "util/Clipboard.hpp"
#include "util/CustomMessageActions.hpp"
#include "util/ModerationHistory.hpp"
#include "util/PaletteFavorites.hpp"
#include "util/PowerCommands.hpp"
#include "widgets/dialogs/ChatTriageTools.hpp"
#include "widgets/dialogs/CrossChatTools.hpp"
#include "widgets/dialogs/RoomReviewDialog.hpp"
#include "widgets/dialogs/RoomToolsDialog.hpp"
#include "widgets/dialogs/HistoryPowerTools.hpp"
#include "widgets/dialogs/SavedMessagesDialog.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/dialogs/SetupPackDialog.hpp"
#include "widgets/dialogs/TestDriveDialog.hpp"
#include "widgets/dialogs/switcher/QuickSwitcherPopup.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitHeader.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/Window.hpp"

#ifdef Q_OS_MACOS
#    include "util/MacOsHelpers.h"
#endif

#include <QAbstractItemModel>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <functional>

namespace chatterino {
namespace {

using namespace literals;

constexpr auto RUN_HOTKEY_ACTION = "runPowerCommand";
constexpr std::array RECIPE_STEPS = {
    PowerCommandStep::SaveWithNote,      PowerCommandStep::CopyFormatted,
    PowerCommandStep::JumpToLive,        PowerCommandStep::ToggleReadingView,
    PowerCommandStep::OpenSavedMessages,
};

struct CommandContext {
    QPointer<Window> window;
    QPointer<Split> split;
    std::optional<SavedMessage> message;
};

Split *activeSplit(Window *window)
{
    auto *page =
        dynamic_cast<SplitContainer *>(window->getNotebook().getSelectedPage());
    return page ? page->getSelectedSplit() : nullptr;
}

QString commandDirectory()
{
    return getApp()->getPaths().miscDirectory;
}

struct PaletteEntry {
    QString id;
    QString label;
    QString description;
    std::function<void()> action;
    std::optional<PowerCommand> command;
    bool needsSplit = false;
};
std::vector<PaletteEntry> builtInTools(const CommandContext &context)
{
    std::vector<PaletteEntry> tools{
        {u"builtin:ask-muggy"_s, u"Ask Muggy"_s,
         u"Describe a change, preview it, and apply it to MuggyRino."_s,
         [context] { showAskMuggy(context.window, context.split); }},
        {u"builtin:getting-started"_s, u"Getting started"_s,
         u"Open a chat, try a sample chat, or bring settings from another Chatterino fork."_s,
         [context] {
             showMuggyRinoWelcome(context.window);
         }},
        {u"builtin:quick-switcher"_s, u"Quick Switcher"_s,
         u"Find a channel or tab you already have open."_s,
         [context] {
             (new QuickSwitcherPopup(context.window))->show();
         }},
        {u"builtin:search-open-chat"_s,
         u"Search open chat"_s,
         u"Find a message still loaded in your tabs."_s,
         [context] {
             context.split->showSearch(false);
         },
         {},
         true},
        {u"builtin:search-local-chat-history"_s, u"Search local chat history"_s,
         u"Search recorded days across channels and open the lines around a match."_s,
         [context] {
             showGlobalLocalHistory(context.window);
         }},
        {u"builtin:preview-local-rule"_s,
         u"Preview a rule against local chat"_s,
         u"Try a proposed highlight or filter against recorded messages."_s,
         [context] {
             showLocalRulePreview(context.window);
         }},
        {u"builtin:workspace-scenes"_s, u"Workspace Scenes"_s,
         u"Save or open a named set of tabs, filters, and appearance settings."_s,
         [context] {
             showWorkspaceScenes(context.window);
         }},
        {u"builtin:undo-workspace-scene"_s, u"Undo workspace scene"_s,
         u"Return to the workspace you used before opening a scene."_s,
         [context] {
             undoWorkspaceScene(context.window);
         }},
        {u"builtin:chat-catch-up"_s,
         u"Chat Catch-up"_s,
         u"Find important messages that arrived while you were reading."_s,
         [context] {
             showChatCatchUp(context.split);
         },
         {},
         true},
        {u"builtin:twitch-message-styles"_s, u"Twitch message styles"_s,
         u"Style replies, Power-ups, and other Twitch messages in the active split."_s,
         [context] {
             if (context.split->getChannel()->isTwitchChannel())
             {
                 showChatMessageStyleEditor(*context.split);
             }
             else
             {
                 QMessageBox::information(context.window, u"Twitch message styles"_s,
                                          u"Select a Twitch chat split to edit its message styles."_s);
             }
         }, {}, true},
        {u"builtin:twitch-power-up-cards"_s, u"Twitch Custom Power-up cards"_s,
         u"Review Custom Power-up redemptions from your channel."_s,
         [context] {
             if (context.split->getChannel()->getType() == Channel::Type::Twitch)
             {
                 showTwitchPowerUpCards(*context.split);
             }
             else
             {
                 QMessageBox::information(context.window, u"Twitch Power-up cards"_s,
                                          u"Open your own Twitch chat to see its Power-up cards."_s);
             }
         }, {}, true},
        {u"builtin:personal-inbox"_s, u"Personal Inbox"_s,
         u"Review chat events matched by your local rules."_s,
         [context] {
             showPersonalInbox(context.window);
         }},
        {u"builtin:compare-chat-moments"_s, u"Compare chat moments"_s,
         u"Compare different channels around the same time in your local logs."_s,
         [context] {
             showCompareChatMoments(context.window);
         }},
        {u"builtin:personal-chatter-labels"_s, u"Personal Chatter Labels"_s,
         u"Label individual accounts so you can find them together across platforms."_s,
         [context] {
             showChatterLabels(context.window, commandDirectory());
         }},
        {u"builtin:test-drive"_s, u"Test Drive"_s,
         u"Try themes, emote sizes, badge sizes, and scrolling in sample chats."_s,
         [context] {
             showTestDrive(context.window);
         }},
        {u"builtin:share-setup-pack"_s, u"Share setup pack"_s,
         u"Export selected themes, workspace scenes, and user commands, or preview a pack to import."_s,
         [context] {
             showSetupPack(context.window);
         }},
        {u"builtin:action-availability"_s,
         u"Action Availability"_s,
         u"See what the current platform and send destination support."_s,
         [context] {
             showActionAvailability(context.split);
         },
         {},
         true},
        {u"builtin:moderation-history"_s, u"Mod action history"_s,
         u"Review your recent moderation actions and results."_s,
         [context] {
             moderationhistory::show(context.window);
         }},
        {u"builtin:catch-up-across-rooms"_s, u"Catch up across rooms"_s,
         u"Review unread chat in an open creator group."_s,
         [context] {
             showGroupCatchUp(context.window);
         }},
        {u"builtin:room-role-preset"_s,
         u"Room role preset"_s,
         u"Choose an appearance and shortcut for the current room."_s,
         [context] {
             showRoomPreset(context.split);
         },
         {},
         true},
        {u"builtin:quick-replies"_s,
         u"Quick replies"_s,
         u"Save or insert a reply into this room's draft."_s,
         [context] {
             showRoomReplies(context.split);
         },
         {},
         true},
        {u"builtin:cross-room-review-queue"_s, u"Cross-room review queue"_s,
         u"Review saved cases and confirm channel-specific moderation actions."_s,
         [context] {
             showRoomReviewQueue(context.window);
         }},
        {u"builtin:saved-messages"_s, u"Saved Messages"_s,
         u"Open the messages and private notes you saved."_s,
         [context] {
             SavedMessagesDialog::showFor(context.window);
         }},
        {u"builtin:my-message-actions"_s, u"My Message Actions"_s,
         u"Configure actions for the right-click message menu."_s,
         [context] {
             showCustomMessageActionsEditor(context.window, commandDirectory());
         }},
        {u"builtin:toggle-reading-view"_s,
         u"Toggle Reading View"_s,
         u"Adjust text and motion temporarily in the active split."_s,
         [context] {
             context.split->toggleReadingView();
         },
         {},
         true},
        {u"builtin:pop-out-on-top"_s, u"Pop out and keep on top"_s,
         u"Open a small floating window for this split."_s,
         [context] {
             context.split->popup(true);
         },
         {},
         true},
        {u"builtin:chat-text-size"_s, u"Chat text size…"_s,
         u"Adjust the text size for this chat and see the change live."_s,
         [context] {
             showChatAppearanceEditor(context.split, u"Chat text size"_s);
         },
         {},
         true},
        {u"builtin:chat-badge-size"_s, u"Chat badge size…"_s,
         u"Adjust badge size for the current chat."_s,
         [context] {
             showChatAppearanceEditor(context.split, u"Chat badge size"_s);
         },
         {},
         true},
        {u"builtin:chat-line-spacing"_s, u"Chat line spacing…"_s,
         u"Adjust spacing between messages in the current chat."_s,
         [context] {
             showChatAppearanceEditor(context.split, u"Line spacing"_s);
         },
         {},
         true},
        {u"builtin:favorite-settings"_s, u"Favorite settings"_s,
         u"Open the settings you marked as favorites."_s,
         [] {
             SettingsDialog::showDialog(SettingsDialogPreference::Favorites);
         }},
    };
    if (const auto recipes = askmuggy::readRecipes(commandDirectory()))
    {
        for (const auto &recipe : *recipes)
        {
            tools.push_back({u"ask-muggy:recipe:"_s + recipe.name,
                             u"Ask Muggy · %1"_s.arg(recipe.name),
                             u"Open a local preview of this saved recipe."_s,
                             [context, recipe] { showAskMuggyRecipe(context.window, context.split, recipe); }});
        }
    }
    return tools;
}

QString operationPreview(const PowerCommand &command,
                         const SavedMessage &message)
{
    QStringList details;
    int index = 0;
    for (const auto step : command.steps)
    {
        details.append(u"%1. %2"_s.arg(++index).arg(powerStepLabel(step)));
        if (step == PowerCommandStep::SaveWithNote ||
            step == PowerCommandStep::CopyFormatted)
        {
            const bool note = step == PowerCommandStep::SaveWithNote;
            auto rendered = formatMessageActionTemplate(
                note ? command.noteTemplate : command.copyTemplate, message,
                note);
            details.append(rendered ? (rendered->isEmpty()
                                           ? u"   (Empty note)"_s
                                           : u"   "_s + rendered->left(750))
                                    : u"   "_s + rendered.error());
        }
    }
    return details.join(u'\n');
}

SavedMessage sampleMessage()
{
    return {
        .platform = u"Twitch"_s,
        .channel = u"game_room"_s,
        .author = u"viewer"_s,
        .text = u"Hold jump to reach the higher ledge."_s,
        .sentAt = QDateTime::currentDateTime(),
    };
}

QString checkContext(const PowerCommand &command, const CommandContext &context)
{
    const auto uses = [&](PowerCommandStep step) {
        return std::ranges::find(command.steps, step) != command.steps.end();
    };
    if ((uses(PowerCommandStep::CopyFormatted) ||
         uses(PowerCommandStep::SaveWithNote)) &&
        !context.message)
    {
        return u"Select text within one public chat message, or right-click the message and choose Run command on this message."_s;
    }
    if ((uses(PowerCommandStep::JumpToLive) ||
         uses(PowerCommandStep::ToggleReadingView)) &&
        !context.split)
    {
        return u"Open a chat split first."_s;
    }
    if (uses(PowerCommandStep::SaveWithNote) && !getSettings()->isSaveEnabled())
    {
        return u"Saving is disabled for this app session."_s;
    }
    return {};
}

QString runRecipe(const PowerCommand &command, const CommandContext &context)
{
    const auto problem = checkContext(command, context);
    if (!problem.isEmpty())
    {
        return problem;
    }
    std::vector<QString> rendered(command.steps.size());
    for (size_t index = 0; index < command.steps.size(); ++index)
    {
        const auto step = command.steps[index];
        if (step == PowerCommandStep::SaveWithNote ||
            step == PowerCommandStep::CopyFormatted)
        {
            const bool note = step == PowerCommandStep::SaveWithNote;
            const auto result = formatMessageActionTemplate(
                note ? command.noteTemplate : command.copyTemplate,
                *context.message, note);
            if (!result)
            {
                return result.error();
            }
            rendered[index] = *result;
        }
    }
    for (size_t index = 0; index < command.steps.size(); ++index)
    {
        switch (command.steps[index])
        {
            case PowerCommandStep::SaveWithNote: {
                auto message = *context.message;
                message.note = rendered[index];
                const auto saved =
                    saveChatMessage(commandDirectory(), std::move(message));
                if (!saved)
                {
                    return u"Stopped at step %1: %2"_s.arg(index + 1).arg(
                        saved.error());
                }
                break;
            }
            case PowerCommandStep::CopyFormatted:
                crossPlatformCopy(rendered[index]);
                break;
            case PowerCommandStep::JumpToLive:
                context.split->getChannelView().jumpToLiveForCommand();
                context.split->setFocus(Qt::ShortcutFocusReason);
                break;
            case PowerCommandStep::ToggleReadingView:
                context.split->toggleReadingView();
                break;
            case PowerCommandStep::OpenSavedMessages:
                SavedMessagesDialog::showFor(context.window);
                break;
        }
    }
    return {};
}

void applyPalette(QDialog &dialog)
{
    auto palette = getTheme()->palette;
    palette.setColor(QPalette::Window, getTheme()->window.background);
    palette.setColor(QPalette::WindowText, getTheme()->window.text);
    dialog.setPalette(palette);
}

bool editRecipe(QWidget *parent, const std::optional<PowerCommand> &original)
{
    QDialog dialog(parent);
    applyPalette(dialog);
    dialog.setWindowTitle(original ? u"Edit user command"_s
                                   : u"Build a user command"_s);
    dialog.resize(610, 660);
    auto *layout = new QVBoxLayout(&dialog);
    auto *name = new QLineEdit(&dialog);
    name->setMaxLength(80);
    name->setAccessibleName(u"Command name"_s);
    name->setPlaceholderText(u"Clip notes"_s);
    auto *form = new QFormLayout;
    form->addRow(u"&Name"_s, name);
    layout->addLayout(form);
    auto *steps = new QListWidget(&dialog);
    steps->setAccessibleName(u"Command steps in order"_s);
    steps->setDragDropMode(QAbstractItemView::InternalMove);
    steps->setMinimumHeight(100);
    layout->addWidget(steps, 1);

    auto *controls = new QHBoxLayout;
    auto *available = new QComboBox(&dialog);
    available->setAccessibleName(u"Step to add"_s);
    for (const auto step : RECIPE_STEPS)
    {
        available->addItem(powerStepLabel(step), static_cast<int>(step));
    }
    auto *add = new QPushButton(u"Add step"_s, &dialog);
    auto *up = new QPushButton(u"Up"_s, &dialog);
    auto *down = new QPushButton(u"Down"_s, &dialog);
    auto *remove = new QPushButton(u"Remove step"_s, &dialog);
    controls->addWidget(available, 1);
    for (auto *button : {add, up, down, remove})
    {
        controls->addWidget(button);
    }
    layout->addLayout(controls);
    auto *note = new QLineEdit(&dialog);
    note->setMaxLength(1024);
    note->setAccessibleName(u"Private note template"_s);
    auto *copy = new QPlainTextEdit(&dialog);
    copy->setAccessibleName(u"Clipboard template"_s);
    copy->setMaximumHeight(65);
    auto *templates = new QFormLayout;
    templates->addRow(u"Private note"_s, note);
    templates->addRow(u"Clipboard format"_s, copy);
    layout->addLayout(templates);
    auto *tokens = new QLabel(
        u"Templates support {time}, {channel}, {author}, {message}, and {platform}."_s,
        &dialog);
    tokens->setWordWrap(true);
    layout->addWidget(tokens);
    auto *preview = new QPlainTextEdit(&dialog);
    preview->setAccessibleName(u"Preview using a sample message"_s);
    preview->setReadOnly(true);
    preview->setMinimumHeight(100);
    layout->addWidget(new QLabel(u"Preview with a sample message"_s, &dialog));
    layout->addWidget(preview, 2);
    auto *status = new QLabel(&dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);

    const QString id = original
                           ? original->id
                           : QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto addStep = [steps](PowerCommandStep step) {
        auto *item = new QListWidgetItem(powerStepLabel(step), steps);
        item->setData(Qt::UserRole, static_cast<int>(step));
    };
    if (original)
    {
        name->setText(original->name);
        for (auto step : original->steps)
        {
            addStep(step);
        }
    }
    else
    {
        addStep(PowerCommandStep::SaveWithNote);
        addStep(PowerCommandStep::CopyFormatted);
        addStep(PowerCommandStep::JumpToLive);
    }
    note->setText(original ? original->noteTemplate
                           : u"Clip idea · #{channel}"_s);
    copy->setPlainText(original
                           ? original->copyTemplate
                           : u"[{time}] #{channel} · {author}: {message}"_s);

    const auto value = [=] {
        PowerCommand command{.id = id,
                             .name = name->text().trimmed(),
                             .noteTemplate = note->text(),
                             .copyTemplate = copy->toPlainText()};
        for (int row = 0; row < steps->count(); ++row)
        {
            command.steps.push_back(static_cast<PowerCommandStep>(
                steps->item(row)->data(Qt::UserRole).toInt()));
        }
        return command;
    };
    const auto sample = sampleMessage();
    const auto refresh = [=] {
        const auto command = value();
        const auto has = [&](PowerCommandStep step) {
            return std::ranges::find(command.steps, step) !=
                   command.steps.end();
        };
        note->setEnabled(has(PowerCommandStep::SaveWithNote));
        copy->setEnabled(has(PowerCommandStep::CopyFormatted));
        add->setEnabled(!has(
            static_cast<PowerCommandStep>(available->currentData().toInt())));
        up->setEnabled(steps->currentRow() > 0);
        down->setEnabled(steps->currentRow() >= 0 &&
                         steps->currentRow() + 1 < steps->count());
        remove->setEnabled(steps->currentRow() >= 0);
        buttons->button(QDialogButtonBox::Save)
            ->setEnabled(!command.name.isEmpty() && !command.steps.empty());
        preview->setPlainText(operationPreview(command, sample));
    };
    QObject::connect(name, &QLineEdit::textChanged, &dialog, refresh);
    QObject::connect(note, &QLineEdit::textChanged, &dialog, refresh);
    QObject::connect(copy, &QPlainTextEdit::textChanged, &dialog, refresh);
    QObject::connect(steps, &QListWidget::currentRowChanged, &dialog, refresh);
    QObject::connect(steps->model(), &QAbstractItemModel::rowsMoved, &dialog,
                     refresh);
    QObject::connect(available, &QComboBox::currentIndexChanged, &dialog,
                     refresh);
    QObject::connect(add, &QPushButton::clicked, &dialog, [=] {
        addStep(
            static_cast<PowerCommandStep>(available->currentData().toInt()));
        steps->setCurrentRow(steps->count() - 1);
        refresh();
    });
    const auto moveStep = [=](int direction) {
        const int row = steps->currentRow();
        if (row >= 0 && row + direction >= 0 &&
            row + direction < steps->count())
        {
            steps->insertItem(row + direction, steps->takeItem(row));
            steps->setCurrentRow(row + direction);
            refresh();
        }
    };
    QObject::connect(up, &QPushButton::clicked, &dialog, [moveStep] {
        moveStep(-1);
    });
    QObject::connect(down, &QPushButton::clicked, &dialog, [moveStep] {
        moveStep(1);
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [=] {
        delete steps->takeItem(steps->currentRow());
        refresh();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (!getSettings()->isSaveEnabled())
        {
            status->setText(u"Saving is disabled for this app session."_s);
            return;
        }
        const auto result =
            editPowerCommand(commandDirectory(), original, value());
        if (!result)
        {
            status->setText(result.error());
            return;
        }
        dialog.accept();
    });
    steps->setCurrentRow(0);
    refresh();
    name->setFocus();
    return dialog.exec() == QDialog::Accepted;
}

std::vector<std::shared_ptr<Hotkey>> recipeHotkeys(const PowerCommand &command)
{
    return getApp()->getHotkeys()->getHotkeys(HotkeyCategory::Window,
                                              RUN_HOTKEY_ACTION,
                                              std::vector<QString>{command.id});
}

void bindShortcut(QWidget *parent, const PowerCommand &command)
{
    const auto existing = recipeHotkeys(command);
    auto *hotkeys = getApp()->getHotkeys();
    QDialog dialog(parent);
    applyPalette(dialog);
    dialog.setWindowTitle(u"User command shortcut"_s);
    auto *layout = new QVBoxLayout(&dialog);
    auto *label = new QLabel(
        u"Press a shortcut for %1. Clear it to remove the binding."_s.arg(
            command.name),
        &dialog);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *shortcut = new QKeySequenceEdit(&dialog);
    if (!existing.empty())
    {
        shortcut->setKeySequence(existing.front()->keySequence());
    }
    layout->addWidget(shortcut);
    auto *status = new QLabel(&dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    auto *clear =
        buttons->addButton(u"Clear shortcut"_s, QDialogButtonBox::ResetRole);
    QObject::connect(clear, &QPushButton::clicked, shortcut,
                     &QKeySequenceEdit::clear);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (!getSettings()->isSaveEnabled())
        {
            status->setText(u"Saving is disabled for this app session."_s);
            return;
        }
        const auto sequence = shortcut->keySequence();
        const auto oldName =
            existing.empty() ? QString{} : existing.front()->name();
        if (!sequence.isEmpty())
        {
            constexpr auto modifiers =
                Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
            if (sequence.count() != 1 ||
                !(sequence[0].keyboardModifiers() & modifiers))
            {
                status->setText(
                    u"Choose one combination with Command, Control, Alt, or Meta."_s);
                return;
            }
            if (hotkeys->keySequenceInUse(sequence, oldName))
            {
                status->setText(
                    u"That shortcut overlaps an existing MuggyRino shortcut."_s);
                return;
            }
            auto binding = std::make_shared<Hotkey>(
                HotkeyCategory::Window, sequence, RUN_HOTKEY_ACTION,
                std::vector<QString>{command.id},
                oldName.isEmpty() ? u"User command · %1"_s.arg(command.name)
                                  : oldName);
            if (oldName.isEmpty() && hotkeys->getHotkeyByName(binding->name()))
            {
                status->setText(
                    u"A shortcut uses that command name. Rename the command or remove the existing named shortcut in Settings."_s);
                return;
            }
            if (oldName.isEmpty())
            {
                hotkeys->addHotkey(std::move(binding));
            }
            else
            {
                hotkeys->replaceHotkey(oldName, std::move(binding));
            }
        }
        else if (!oldName.isEmpty())
        {
            hotkeys->removeHotkey(oldName);
        }
        hotkeys->save();
        getSettings()->requestSave();
        dialog.accept();
    });
    layout->addWidget(buttons);
    shortcut->setFocus();
    dialog.exec();
}

}  // namespace

QString runPowerCommandHotkey(Window *window, const QString &id)
{
    const auto commands = loadPowerCommands(commandDirectory());
    if (!commands)
    {
        return commands.error();
    }
    const auto command = std::ranges::find(*commands, id, &PowerCommand::id);
    if (command == commands->end())
    {
        return u"This user command no longer exists."_s;
    }
    auto *split = activeSplit(window);
    CommandContext context{
        window, split,
        split ? split->getChannelView().selectedMessageForCommand()
              : std::nullopt};
    const auto result = runRecipe(*command, context);
    if (result.isEmpty())
    {
        QToolTip::showText(window->mapToGlobal(QPoint(window->width() / 2, 26)),
                           u"Command complete"_s, window, {}, 1400);
    }
    return result;
}

namespace {

void populateFeaturedTools(QMenu *menu, const CommandContext &context)
{
    auto pins = loadPaletteFavorites(commandDirectory());
    auto entries = builtInTools(context);
    if (pins)
    {
        if (pins->isEmpty())
        {
            *pins = QStringList{u"builtin:pop-out-on-top"_s,
                                u"builtin:saved-messages"_s,
                                u"builtin:chat-text-size"_s};
        }
        if (std::ranges::any_of(*pins, [](const QString &id) {
                return id.startsWith("command:"_L1);
            }))
        {
            if (const auto recipes = loadPowerCommands(commandDirectory()))
            {
                for (const auto &recipe : *recipes)
                {
                    entries.push_back({u"command:"_s + recipe.id, recipe.name,
                                       u"User command"_s, {}, recipe});
                }
            }
        }
        for (const auto &id : *pins)
        {
            // Leave room for the management action on short screens.
            if (menu->actions().size() >= 8)
            {
                break;
            }
            const auto entry = std::ranges::find(entries, id, &PaletteEntry::id);
            if (entry == entries.end())
            {
                continue;
            }
            const auto error = entry->command ? checkContext(*entry->command, context)
                                              : QString{};
            auto *action = menu->addAction(
                entry->label, context.split, [context, tool = *entry] {
                    if (!context.window || (tool.needsSplit && !context.split))
                    {
                        return;
                    }
                    if (tool.command)
                    {
                        const auto result = runRecipe(*tool.command, context);
                        QToolTip::showText(
                            QCursor::pos(),
                            result.isEmpty() ? u"Command complete"_s : result,
                            context.window);
                        return;
                    }
                    tool.action();
                });
            action->setEnabled(error.isEmpty());
            action->setToolTip(error.isEmpty() ? entry->description : error);
        }
    }
    else
    {
        menu->addAction(u"Featured tools unavailable"_s)->setEnabled(false);
    }
    if (!menu->actions().isEmpty())
    {
        menu->addSeparator();
    }
    auto *manage = menu->addAction(
        u"Manage featured tools…"_s, context.split, [context] {
            if (context.window && context.split)
            {
                showPowerCommandPalette(context.window, context.message,
                                        context.split);
            }
        });
    manage->setToolTip(u"Pin tools in the Command Palette and move them up or down."_s);
}

}  // namespace

void addFeaturedToolsMenu(QMenu &parent, Split *split)
{
    auto *window = qobject_cast<Window *>(split->window());
    if (!window)
    {
        return;
    }
    auto *menu = parent.addMenu(u"Featured Tools"_s);
    menu->setToolTipsVisible(true);
    menu->addAction(u"Manage featured tools…"_s)->setEnabled(false);
    QObject::connect(
        menu, &QMenu::aboutToShow, menu,
        [menu, window = QPointer<Window>(window),
         split = QPointer<Split>(split)] {
            if (!window || !split)
            {
                return;
            }
            menu->clear();
            populateFeaturedTools(
                menu, {window, split,
                       split->getChannelView().selectedMessageForCommand()});
        });
    parent.addSeparator();
}

void showPowerCommandPalette(Window *window,
                             std::optional<SavedMessage> message,
                             Split *contextSplit, QWidget *dialogParent)
{
    if (!window)
    {
        return;
    }
    auto *split = contextSplit ? contextSplit : activeSplit(window);
    if (!message && split)
    {
        message = split->getChannelView().selectedMessageForCommand();
    }
    const CommandContext context{window, split, std::move(message)};
    auto *dialog = new QDialog(dialogParent ? dialogParent : window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(u"Command Palette"_s);
    dialog->resize(680, 535);
    applyPalette(*dialog);

    auto *layout = new QVBoxLayout(dialog);
    auto *search = new QLineEdit(dialog);
    search->setAccessibleName(u"Search commands"_s);
    search->setPlaceholderText(u"Search commands…"_s);
    search->setClearButtonEnabled(true);
    auto *searchRow = new QHBoxLayout;
    searchRow->addWidget(search, 1);
    auto *pin = new QPushButton(u"Pin"_s, dialog);
    pin->setAutoDefault(false);
    searchRow->addWidget(pin);
    auto *moveUp = new QToolButton(dialog);
    moveUp->setText(u"↑"_s);
    moveUp->setFocusPolicy(Qt::StrongFocus);
    moveUp->setAccessibleName(u"Move featured tool up"_s);
    moveUp->setToolTip(moveUp->accessibleName());
    searchRow->addWidget(moveUp);
    auto *moveDown = new QToolButton(dialog);
    moveDown->setText(u"↓"_s);
    moveDown->setFocusPolicy(Qt::StrongFocus);
    moveDown->setAccessibleName(u"Move featured tool down"_s);
    moveDown->setToolTip(moveDown->accessibleName());
    searchRow->addWidget(moveDown);
    layout->addLayout(searchRow);
    auto *commandsView = new QListWidget(dialog);
    commandsView->setAccessibleName(u"Available commands"_s);
    layout->addWidget(commandsView, 2);
    auto *details = new QPlainTextEdit(dialog);
    details->setAccessibleName(u"Command details and result preview"_s);
    details->setReadOnly(true);
    details->setMinimumHeight(102);
    layout->addWidget(details, 1);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *add =
        buttons->addButton(u"Build command…"_s, QDialogButtonBox::ActionRole);
    auto *edit = buttons->addButton(u"Edit…"_s, QDialogButtonBox::ActionRole);
    auto *bind =
        buttons->addButton(u"Shortcut…"_s, QDialogButtonBox::ActionRole);
    auto *remove =
        buttons->addButton(u"Remove"_s, QDialogButtonBox::ActionRole);
    auto *run = buttons->addButton(u"Run"_s, QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);

    const auto builtins = builtInTools(context);
    auto entries = std::make_shared<std::vector<PaletteEntry>>();
    auto favorites = std::make_shared<ExpectedStr<QStringList>>(QStringList{});
    const auto isPinned = [favorites](const QString &id) {
        return *favorites && (*favorites)->contains(id);
    };
    const auto selected = [entries, commandsView]() -> const PaletteEntry * {
        auto *item = commandsView->currentItem();
        if (!item || item->isHidden())
        {
            return nullptr;
        }
        const auto index = item->data(Qt::UserRole).toUInt();
        return index < entries->size() ? &entries->at(index) : nullptr;
    };
    const auto refreshDetail = [=] {
        const auto *entry = selected();
        const bool custom = entry && entry->command;
        const bool pinned = entry && isPinned(entry->id);
        pin->setText(pinned ? u"Unpin"_s : u"Pin"_s);
        pin->setAccessibleName(pinned ? u"Unpin selected command"_s
                                      : u"Pin selected command"_s);
        pin->setToolTip(pinned ? u"Remove from the top of the list and Featured Tools"_s
                               : u"Show in Featured Tools and at the top of this list"_s);
        pin->setEnabled(entry && favorites->has_value() &&
                        getSettings()->isSaveEnabled());
        const auto position = pinned ? (*favorites)->indexOf(entry->id) : -1;
        moveUp->setEnabled(pin->isEnabled() && position > 0);
        moveDown->setEnabled(pin->isEnabled() && position >= 0 &&
                             position + 1 < (*favorites)->size());
        edit->setEnabled(custom);
        bind->setEnabled(custom);
        remove->setEnabled(custom);
        run->setEnabled(entry != nullptr);
        details->clear();
        if (!entry)
        {
            details->setPlainText(u"No commands match."_s);
            return;
        }
        if (custom)
        {
            const auto problem = checkContext(*entry->command, context);
            run->setEnabled(problem.isEmpty());
            auto preview = u"Preview using %1\n\n"_s.arg(
                context.message ? u"the selected message"_s
                                : u"a sample message"_s);
            preview += operationPreview(
                *entry->command, context.message.value_or(sampleMessage()));
            if (!problem.isEmpty())
            {
                preview += u"\n\n"_s + problem;
            }
            details->setPlainText(preview);
        }
        else
        {
            run->setEnabled(!entry->needsSplit || context.split);
            details->setPlainText(entry->description +
                                  (entry->needsSplit && !context.split
                                       ? u"\n\nOpen a chat split first."_s
                                       : QString{}));
        }
    };
    const auto filter = [=] {
        const QString words = search->text().trimmed();
        QListWidgetItem *first = nullptr;
        for (int row = 0; row < commandsView->count(); ++row)
        {
            auto *item = commandsView->item(row);
            const auto &entry = entries->at(item->data(Qt::UserRole).toUInt());
            const bool show =
                entry.label.contains(words, Qt::CaseInsensitive) ||
                entry.description.contains(words, Qt::CaseInsensitive);
            item->setHidden(!show);
            if (show && !first)
            {
                first = item;
            }
        }
        if (!selected())
        {
            commandsView->setCurrentItem(first);
        }
        refreshDetail();
    };
    const auto reload = [=] {
        const auto *selection = selected();
        const QString selectedId = selection ? selection->id : QString{};
        const QSignalBlocker blocked(commandsView);
        commandsView->clear();
        *entries = builtins;
        *favorites = loadPaletteFavorites(commandDirectory());
        const auto recipes = loadPowerCommands(commandDirectory());
        QStringList errors;
        if (!recipes)
        {
            errors.append(recipes.error());
        }
        if (!*favorites)
        {
            errors.append(favorites->error());
        }
        status->setText(errors.join(u'\n'));
        if (recipes)
        {
            for (const auto &command : *recipes)
            {
                entries->push_back({u"command:"_s + command.id,
                                    command.name,
                                    u"User command"_s,
                                    {},
                                    command});
            }
        }
        if (*favorites && !(*favorites)->isEmpty())
        {
            const auto rank = [&](const PaletteEntry &entry) {
                const auto index = (*favorites)->indexOf(entry.id);
                return index >= 0 ? index : (*favorites)->size();
            };
            std::stable_sort(entries->begin(), entries->end(),
                             [&](const PaletteEntry &left, const PaletteEntry &right) {
                                 return rank(left) < rank(right);
                             });
        }
        for (size_t index = 0; index < entries->size(); ++index)
        {
            const auto &entry = entries->at(index);
            const bool pinned = isPinned(entry.id);
            auto display = pinned ? u"★  "_s + entry.label : entry.label;
            if (entry.command)
            {
                const auto hotkeys = recipeHotkeys(*entry.command);
                if (!hotkeys.empty())
                {
                    display +=
                        u"   ·   "_s + hotkeys.front()->keySequence().toString(
                                           QKeySequence::NativeText);
                }
            }
            auto *item = new QListWidgetItem(display, commandsView);
            item->setData(Qt::UserRole, static_cast<uint>(index));
            if (pinned)
            {
                item->setData(Qt::AccessibleTextRole,
                              u"%1, pinned"_s.arg(entry.label));
            }
            if (entry.id == selectedId)
            {
                commandsView->setCurrentItem(item);
            }
        }
        filter();
    };
    bool motion =
        dialog->style()->styleHint(QStyle::SH_Widget_Animation_Duration,
                                   nullptr, dialog) > 0;
#ifdef Q_OS_MACOS
    motion = motion && !macOSPrefersReducedMotion();
#endif
    QPropertyAnimation *feedback = nullptr;
    if (motion)
    {
        auto *opacity = new QGraphicsOpacityEffect(status);
        opacity->setOpacity(1.0);
        status->setGraphicsEffect(opacity);
        feedback = new QPropertyAnimation(opacity, "opacity", dialog);
        feedback->setDuration(130);
        feedback->setStartValue(0.6);
        feedback->setEndValue(1.0);
    }
    const auto execute = [=] {
        const auto *found = selected();
        if (!found || !run->isEnabled())
        {
            return;
        }
        const auto entry = *found;
        if (!entry.command)
        {
            dialog->close();
            entry.action();
            return;
        }
        const auto error = runRecipe(*entry.command, context);
        status->setText(error.isEmpty() ? u"Command complete."_s : error);
        if (error.isEmpty() && feedback)
        {
            feedback->stop();
            feedback->start();
        }
    };
    QObject::connect(search, &QLineEdit::textChanged, dialog, filter);
    QObject::connect(search, &QLineEdit::returnPressed, dialog, execute);
    for (const auto direction : {-1, 1})
    {
        auto *move = new QShortcut(QKeySequence(direction < 0 ? Qt::Key_Up : Qt::Key_Down), search);
        move->setContext(Qt::WidgetShortcut);
        QObject::connect(move, &QShortcut::activated, dialog, [commandsView, direction] {
            for (int row = commandsView->currentRow() + direction;
                 row >= 0 && row < commandsView->count(); row += direction)
            {
                if (!commandsView->item(row)->isHidden())
                {
                    commandsView->setCurrentRow(row);
                    return;
                }
            }
        });
    }
    QObject::connect(commandsView, &QListWidget::currentRowChanged, dialog,
                     refreshDetail);
    QObject::connect(commandsView, &QListWidget::itemActivated, dialog,
                     execute);
    QObject::connect(run, &QPushButton::clicked, dialog, execute);
    QObject::connect(pin, &QPushButton::clicked, dialog, [=] {
        const auto *entry = selected();
        if (!entry || !pin->isEnabled() || !getSettings()->isSaveEnabled())
        {
            return;
        }
        const auto result = setPaletteFavorite(commandDirectory(), entry->id,
                                               !isPinned(entry->id));
        if (!result)
        {
            status->setText(result.error());
            return;
        }
        reload();
    });
    const auto movePin = [=](int direction) {
        const auto *entry = selected();
        if (!entry || !getSettings()->isSaveEnabled())
        {
            return;
        }
        const auto result = movePaletteFavorite(commandDirectory(), entry->id,
                                                direction);
        if (!result)
        {
            status->setText(result.error());
            return;
        }
        reload();
    };
    QObject::connect(moveUp, &QToolButton::clicked, dialog, [movePin] {
        movePin(-1);
    });
    QObject::connect(moveDown, &QToolButton::clicked, dialog, [movePin] {
        movePin(1);
    });
    QObject::connect(add, &QPushButton::clicked, dialog, [=] {
        if (editRecipe(dialog, std::nullopt))
        {
            reload();
        }
    });
    QObject::connect(edit, &QPushButton::clicked, dialog, [=] {
        const auto *entry = selected();
        if (entry && entry->command && editRecipe(dialog, entry->command))
        {
            reload();
        }
    });
    QObject::connect(bind, &QPushButton::clicked, dialog, [=] {
        const auto *entry = selected();
        if (entry && entry->command)
        {
            bindShortcut(dialog, *entry->command);
            reload();
        }
    });
    QObject::connect(remove, &QPushButton::clicked, dialog, [=] {
        const auto *entry = selected();
        if (!entry || !entry->command || !getSettings()->isSaveEnabled())
        {
            return;
        }
        const auto command = *entry->command;
        if (QMessageBox::question(dialog, u"Remove user command"_s,
                                  u"Remove this command and its shortcut?"_s,
                                  QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) != QMessageBox::Yes)
        {
            return;
        }
        const auto result =
            editPowerCommand(commandDirectory(), command, std::nullopt);
        if (!result)
        {
            status->setText(result.error());
            return;
        }
        auto *hotkeys = getApp()->getHotkeys();
        for (const auto &key : recipeHotkeys(command))
        {
            hotkeys->removeHotkey(key->name());
        }
        hotkeys->save();
        getSettings()->requestSave();
        const auto favorite = setPaletteFavorite(
            commandDirectory(), u"command:"_s + command.id, false);
        reload();
        if (!favorite)
        {
            status->setText(u"Command removed. %1"_s.arg(favorite.error()));
        }
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    reload();
    search->setFocus();
    dialog->show();
}

}  // namespace chatterino
