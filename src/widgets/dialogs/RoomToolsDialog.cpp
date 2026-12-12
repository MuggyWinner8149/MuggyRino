// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/RoomToolsDialog.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/Clipboard.hpp"
#include "widgets/dialogs/ChatTriageTools.hpp"
#include "widgets/dialogs/CrossChatTools.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitInput.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QSignalBlocker>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace chatterino {
namespace {

constexpr qint64 MAX_ROOM_TOOLS_SIZE = 4 * 1024 * 1024;
constexpr int MAX_REPLIES = 32;

struct Store {
    QString path;
    QJsonObject rooms;
    bool readable = true;
};

Store &roomStore()
{
    static Store store;
    const QString path = QDir(getApp()->getPaths().miscDirectory)
                             .filePath(QStringLiteral("room-tools.json"));
    if (path != store.path)
    {
        store = {.path = path, .rooms = {}, .readable = true};
        QFile file(path);
        if (file.exists())
        {
            if (!file.open(QIODevice::ReadOnly) ||
                file.size() > MAX_ROOM_TOOLS_SIZE)
            {
                store.readable = false;
            }
            else
            {
                const auto document = QJsonDocument::fromJson(file.readAll());
                store.readable = document.isObject();
                store.rooms = document.object();
            }
        }
    }
    return store;
}

QJsonObject roomData(const QString &key)
{
    return roomStore().rooms.value(key).toObject();
}

bool saveRoomData(const QString &key, const QJsonObject &data)
{
    if (key.isEmpty() || !getSettings()->isSaveEnabled())
    {
        return false;
    }
    auto &store = roomStore();
    if (!store.readable)
    {
        return false;
    }
    auto updated = store.rooms;
    if (data.isEmpty())
    {
        updated.remove(key);
    }
    else
    {
        updated.insert(key, data);
    }
    const auto bytes = QJsonDocument(updated).toJson(QJsonDocument::Compact);
    if (bytes.size() > MAX_ROOM_TOOLS_SIZE)
    {
        return false;
    }
    QSaveFile file(store.path);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return false;
    }
    store.rooms = std::move(updated);
    return true;
}

QString replyKey(const ChannelPtr &channel)
{
    if (!channel || channel->isEmpty() ||
        (channel->getType() != Channel::Type::Twitch &&
         !channel->isKickChannel() && !channel->isYouTubeChannel() &&
         !channel->isTikTokChannel()))
    {
        return {};
    }
    return QStringLiteral("replies:%1:%2")
        .arg(static_cast<int>(channel->getType()))
        .arg(channel->getName());
}

QLabel *info(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QDialog *makeDialog(QWidget *parent, const QString &title, int height)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->resize(450, height);
    return dialog;
}

void showRoomToolMessage(QWidget *parent, const QString &title,
                         const QString &message)
{
    auto *dialog = new QMessageBox(QMessageBox::Information, title, message,
                                   QMessageBox::Ok, parent);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

bool safeRoomShortcut(const QKeySequence &sequence)
{
    return sequence.isEmpty() ||
           (sequence.count() == 1 &&
            (sequence[0].keyboardModifiers() &
             (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)));
}

QString toolName(RoomRole role)
{
    switch (role)
    {
        case RoomRole::Viewer:
            return QStringLiteral("Catch up across rooms");
        case RoomRole::Vip:
            return QStringLiteral("Quick replies");
        case RoomRole::Moderator:
            return QStringLiteral("Action availability");
        case RoomRole::Default:
            return {};
    }
    return {};
}

QString detectedRole(const ChannelPtr &channel)
{
    const auto *twitch = dynamic_cast<const TwitchChannel *>(channel.get());
    if (twitch == nullptr || twitch->isReadingAnonymously())
    {
        return {};
    }
    if (twitch->isBroadcaster() || twitch->isMod())
    {
        return QStringLiteral("Moderator");
    }
    if (twitch->isVip())
    {
        return QStringLiteral("VIP");
    }
    return {};
}

QString sourceUrl(const SavedMessage &message)
{
    if (message.platform.compare(QStringLiteral("Twitch"),
                                 Qt::CaseInsensitive) == 0)
    {
        return QStringLiteral("https://www.twitch.tv/") +
               QString::fromLatin1(QUrl::toPercentEncoding(message.channel));
    }
    if (message.platform.compare(QStringLiteral("Kick"), Qt::CaseInsensitive) ==
        0)
    {
        return QStringLiteral("https://kick.com/") +
               QString::fromLatin1(QUrl::toPercentEncoding(message.channel));
    }
    return {};
}

}  // namespace

pajlada::Signals::Signal<QString> &roomPresetChanged()
{
    static pajlada::Signals::Signal<QString> signal;
    return signal;
}

RoomPreset roomPresetFor(const QString &key)
{
    if (key.isEmpty())
    {
        return {};
    }
    const auto data = roomData(key);
    const int role = data.value(QStringLiteral("role")).toInt();
    if (role < int(RoomRole::Viewer) || role > int(RoomRole::Moderator))
    {
        return {};
    }
    const ChatAppearance appearance{
        .textSize = data.value(QStringLiteral("textSize")).toInt(),
        .lineSpacing = data.value(QStringLiteral("lineSpacing")).toInt(),
        .stillEmotes =
            data.value(QStringLiteral("stillEmotes")).toBool() ? 1 : 0,
    };
    const auto shortcut = QKeySequence::fromString(
        data.value(QStringLiteral("shortcut")).toString(),
        QKeySequence::PortableText);
    return {RoomRole(role), appearance.normalized(),
            data.value(QStringLiteral("quietHighlights")).toBool(),
            safeRoomShortcut(shortcut) ? shortcut : QKeySequence{}};
}

void updateRoomPresetShortcut(Split &split, const RoomPreset &preset)
{
    auto *shortcut = split.findChild<QShortcut *>(
        QStringLiteral("roomPresetShortcut"), Qt::FindDirectChildrenOnly);
    if (preset.role == RoomRole::Default || preset.shortcut.isEmpty())
    {
        delete shortcut;
        return;
    }
    if (!shortcut)
    {
        shortcut = new QShortcut(&split);
        shortcut->setObjectName(QStringLiteral("roomPresetShortcut"));
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        QObject::connect(shortcut, &QShortcut::activated, &split, [&split] {
            const auto current = roomPresetFor(split.roomPresetKey());
            switch (current.role)
            {
                case RoomRole::Viewer:
                    showGroupCatchUp(split.window());
                    break;
                case RoomRole::Vip:
                    showRoomReplies(&split);
                    break;
                case RoomRole::Moderator:
                    showActionAvailability(&split);
                    break;
                case RoomRole::Default:
                    break;
            }
        });
    }
    shortcut->setKey(preset.shortcut);
    shortcut->setEnabled(
        !getApp()->getHotkeys()->keySequenceInUse(preset.shortcut));
}

void showRoomPreset(Split *split)
{
    if (!split)
    {
        return;
    }
    const auto key = split->roomPresetKey();
    if (key.isEmpty())
    {
        showRoomToolMessage(
            split, QStringLiteral("Room role preset"),
            QStringLiteral("Open a chat to set its room preset."));
        return;
    }
    const auto existing = roomPresetFor(key);
    const QPointer<Split> target(split);
    auto *dialog = makeDialog(split, QStringLiteral("Room role preset"), 350);
    auto *layout = new QVBoxLayout(dialog);
    const bool combined =
        split->getChannel()->getType() == Channel::Type::Multi;
    const auto suggestion =
        combined ? QString{} : detectedRole(split->getSelectedChannel());
    if (combined)
    {
        layout->addWidget(
            info(QStringLiteral("This preset applies to the combined chat."),
                 dialog));
    }
    layout->addWidget(
        info(suggestion.isEmpty()
                 ? QStringLiteral("Choose how this chat should look and which "
                                  "room tool to open with a shortcut.")
                 : QStringLiteral("MuggyRino sees your %1 role in this chat. "
                                  "You can choose any preset.")
                       .arg(suggestion),
             dialog));

    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto *role = new QComboBox(dialog);
    role->addItems({QStringLiteral("No preset"), QStringLiteral("Viewer"),
                    QStringLiteral("VIP"), QStringLiteral("Moderator")});
    form->addRow(QStringLiteral("Preset"), role);
    auto *size = new QComboBox(dialog);
    for (int percent : {0, 85, 100, 115, 130, 150})
    {
        size->addItem(percent ? QStringLiteral("%1%").arg(percent)
                              : QStringLiteral("Use existing settings"),
                      percent);
    }
    form->addRow(QStringLiteral("Chat text"), size);
    auto *spacing = new QComboBox(dialog);
    for (int pixels : {0, 2, 4, 6})
    {
        spacing->addItem(pixels ? QStringLiteral("+%1 px").arg(pixels)
                                : QStringLiteral("Use existing settings"),
                         pixels);
    }
    form->addRow(QStringLiteral("Line spacing"), spacing);
    auto *still = new QCheckBox(QStringLiteral("Keep emotes still"), dialog);
    form->addRow(still);
    auto *quiet = new QCheckBox(
        QStringLiteral("Hide in-chat highlight coloring"), dialog);
    form->addRow(quiet);
    auto *shortcut = new QKeySequenceEdit(existing.shortcut, dialog);
    shortcut->setMaximumSequenceLength(1);
    shortcut->setClearButtonEnabled(true);
    form->addRow(QStringLiteral("Room tool shortcut"), shortcut);
    layout->addLayout(form);

    auto *preview = info({}, dialog);
    preview->setAccessibleName(QStringLiteral("Chat text preview"));
    preview->setMinimumHeight(48);
    layout->addWidget(preview);
    auto *status = info({}, dialog);
    layout->addWidget(status);
    layout->addWidget(info(
        QStringLiteral(
            "Existing channel and split appearance overrides take priority."),
        dialog));
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(buttons);

    role->setCurrentIndex(int(existing.role));
    size->setCurrentIndex(size->findData(existing.appearance.textSize));
    spacing->setCurrentIndex(
        spacing->findData(existing.appearance.lineSpacing));
    still->setChecked(existing.appearance.stillEmotes != 0);
    quiet->setChecked(existing.quietHighlights);
    const QFont baseFont = preview->font();
    const auto updatePreview = [=] {
        const auto selected = RoomRole(role->currentIndex());
        const bool active = selected != RoomRole::Default;
        for (auto *widget :
             std::array<QWidget *, 5>{size, spacing, still, quiet, shortcut})
        {
            widget->setEnabled(active);
        }
        auto font = baseFont;
        const int percent = active ? size->currentData().toInt() : 0;
        if (percent > 0 && font.pointSizeF() > 0)
        {
            font.setPointSizeF(font.pointSizeF() * percent / 100.0);
        }
        preview->setFont(font);
        preview->setText(
            active
                ? QStringLiteral("Chat preview · Shortcut opens %1")
                      .arg(toolName(selected))
                : QStringLiteral("This room follows your existing settings."));
    };
    QObject::connect(role, &QComboBox::currentIndexChanged, dialog,
                     [=](int index) {
                         if (index == int(RoomRole::Viewer))
                         {
                             size->setCurrentIndex(size->findData(115));
                             spacing->setCurrentIndex(spacing->findData(2));
                             still->setChecked(true);
                         }
                         else if (index != int(RoomRole::Default))
                         {
                             size->setCurrentIndex(size->findData(100));
                             spacing->setCurrentIndex(spacing->findData(
                                 index == int(RoomRole::Moderator) ? 2 : 0));
                             still->setChecked(false);
                         }
                         updatePreview();
                     });
    QObject::connect(size, &QComboBox::currentIndexChanged, dialog,
                     updatePreview);
    updatePreview();

    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [=] {
        if (!target || target->roomPresetKey() != key)
        {
            status->setText(QStringLiteral(
                "The chat changed. Reopen this tool in the intended room."));
            return;
        }
        auto data = roomData(key);
        if (role->currentIndex() == int(RoomRole::Default))
        {
            data = {};
        }
        else
        {
            const auto sequence = shortcut->keySequence();
            if (!sequence.isEmpty() &&
                getApp()->getHotkeys()->keySequenceInUse(sequence))
            {
                status->setText(
                    QStringLiteral("That shortcut is already in use. Choose "
                                   "another or leave it empty."));
                return;
            }
            if (!safeRoomShortcut(sequence))
            {
                status->setText(
                    QStringLiteral("Use a shortcut with a modifier so ordinary "
                                   "typing stays in chat."));
                return;
            }
            data = {
                {QStringLiteral("role"), role->currentIndex()},
                {QStringLiteral("textSize"), size->currentData().toInt()},
                {QStringLiteral("lineSpacing"), spacing->currentData().toInt()},
                {QStringLiteral("stillEmotes"), still->isChecked()},
                {QStringLiteral("quietHighlights"), quiet->isChecked()},
                {QStringLiteral("shortcut"),
                 sequence.toString(QKeySequence::PortableText)}};
        }
        if (!saveRoomData(key, data))
        {
            status->setText(QStringLiteral(
                "Couldn’t save this preset to your local profile."));
            return;
        }
        roomPresetChanged().invoke(key);
        dialog->accept();
    });
    dialog->open();
}

void showRoomReplies(Split *split)
{
    if (!split)
    {
        return;
    }
    const auto sending = split->getInput().sendingDestination();
    const auto channel = sending ? sending : split->getSelectedChannel();
    const auto destinationKey = split->getInput().sendingDestinationKey();
    const auto key = replyKey(channel);
    if (key.isEmpty())
    {
        showRoomToolMessage(
            split, QStringLiteral("Quick replies"),
            QStringLiteral("Open a regular chat to manage its replies."));
        return;
    }
    const QPointer<Split> target(split);
    auto *dialog = makeDialog(split, QStringLiteral("Quick replies"), 400);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(info(
        QStringLiteral("Replies for #%1").arg(channel->getName()), dialog));
    auto *preset = new QComboBox(dialog);
    preset->setAccessibleName(QStringLiteral("Saved replies"));
    layout->addWidget(preset);
    auto *name = new QLineEdit(dialog);
    name->setPlaceholderText(QStringLiteral("Reply name, for example Rules"));
    name->setAccessibleName(QStringLiteral("Reply name"));
    name->setMaxLength(60);
    layout->addWidget(name);
    auto *body = new QPlainTextEdit(dialog);
    body->setPlaceholderText(QStringLiteral("Write the reply or paste a link"));
    body->setAccessibleName(QStringLiteral("Reply text"));
    layout->addWidget(body, 1);
    auto *status =
        info(QStringLiteral("Insert adds the text to your draft."), dialog);
    layout->addWidget(status);
    auto *actions = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *save = actions->addButton(QStringLiteral("Save reply"),
                                    QDialogButtonBox::ActionRole);
    auto *remove = actions->addButton(QStringLiteral("Remove"),
                                      QDialogButtonBox::ResetRole);
    auto *insert = new QPushButton(QStringLiteral("Insert into draft"), dialog);
    insert->setAutoDefault(false);
    insert->setEnabled(!destinationKey.isEmpty());
    if (destinationKey.isEmpty())
    {
        status->setText(QStringLiteral(
            "Choose an available send destination to insert a reply."));
    }
    layout->addWidget(insert, 0, Qt::AlignRight);
    layout->addWidget(actions);

    const auto refresh = [=](const QString &choice) {
        const auto replies =
            roomData(key).value(QStringLiteral("items")).toArray();
        const QSignalBlocker blocker(preset);
        preset->clear();
        preset->addItem(QStringLiteral("New reply"), QString{});
        for (const auto &value : replies)
        {
            const auto item = value.toObject();
            preset->addItem(item.value(QStringLiteral("name")).toString(),
                            item.value(QStringLiteral("id")).toString());
        }
        preset->setCurrentIndex(std::max(0, preset->findData(choice)));
    };
    const auto currentIndex = [](const QJsonArray &items,
                                 const QString &id) -> qsizetype {
        if (!id.isEmpty())
        {
            for (qsizetype i = 0; i < items.size(); ++i)
            {
                if (items.at(i)
                        .toObject()
                        .value(QStringLiteral("id"))
                        .toString() == id)
                {
                    return i;
                }
            }
        }
        return -1;
    };
    const auto loadChoice = [=] {
        const auto items =
            roomData(key).value(QStringLiteral("items")).toArray();
        const auto row = currentIndex(items, preset->currentData().toString());
        const auto item = row >= 0 ? items.at(row).toObject() : QJsonObject{};
        name->setText(item.value(QStringLiteral("name")).toString());
        body->setPlainText(item.value(QStringLiteral("text")).toString());
        remove->setEnabled(row >= 0);
    };
    refresh({});
    loadChoice();
    QObject::connect(preset, &QComboBox::currentIndexChanged, dialog,
                     loadChoice);
    QObject::connect(actions, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    QObject::connect(save, &QPushButton::clicked, dialog, [=] {
        const auto title = name->text().trimmed();
        const auto text = body->toPlainText().trimmed();
        const auto selected = preset->currentData().toString();
        auto replies = roomData(key).value(QStringLiteral("items")).toArray();
        const auto row = currentIndex(replies, selected);
        if (row < 0 && !selected.isEmpty())
        {
            status->setText(
                QStringLiteral("This reply was removed in another window. "
                               "Choose New reply to save a copy."));
            return;
        }
        if (title.isEmpty() || text.isEmpty() || text.size() > 500 ||
            (row < 0 && replies.size() >= MAX_REPLIES))
        {
            status->setText(
                QStringLiteral("Add a name and up to 500 characters. Each room "
                               "can hold 32 replies."));
            return;
        }
        const auto id = row < 0
                            ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                            : selected;
        const QJsonObject entry{{QStringLiteral("id"), id},
                                {QStringLiteral("name"), title},
                                {QStringLiteral("text"), text}};
        if (row >= 0)
        {
            replies.replace(row, entry);
        }
        else
        {
            replies.append(entry);
        }
        if (!saveRoomData(key, {{QStringLiteral("items"), replies}}))
        {
            status->setText(QStringLiteral(
                "Couldn’t save this reply to your local profile."));
            return;
        }
        refresh(id);
        loadChoice();
        status->setText(QStringLiteral("Reply saved for this room."));
    });
    QObject::connect(remove, &QPushButton::clicked, dialog, [=] {
        auto replies = roomData(key).value(QStringLiteral("items")).toArray();
        const auto row =
            currentIndex(replies, preset->currentData().toString());
        if (row < 0)
        {
            refresh({});
            loadChoice();
            status->setText(QStringLiteral("That reply was already removed."));
            return;
        }
        replies.removeAt(row);
        if (!saveRoomData(key, {{QStringLiteral("items"), replies}}))
        {
            status->setText(QStringLiteral("Couldn’t remove this reply."));
            return;
        }
        refresh({});
        loadChoice();
        status->setText(QStringLiteral("Reply removed."));
    });
    QObject::connect(insert, &QPushButton::clicked, dialog, [=] {
        if (!target || destinationKey.isEmpty() ||
            target->getInput().sendingDestinationKey() != destinationKey)
        {
            status->setText(
                QStringLiteral("The destination changed. Reopen Quick replies "
                               "in the intended chat."));
            return;
        }
        const auto reply = body->toPlainText().trimmed();
        if (reply.isEmpty())
        {
            status->setText(QStringLiteral("Write or select a reply first."));
            return;
        }
        auto &input = target->getInput();
        auto draft = input.getInputText();
        if (!draft.isEmpty() && !draft.back().isSpace())
        {
            draft += u' ';
        }
        input.setInputText(draft + reply);
        dialog->accept();
        input.setFocus();
    });
    dialog->open();
}

void showRoomHandoff(QWidget *parent, const SavedMessage &message)
{
    auto *dialog = makeDialog(parent, QStringLiteral("Prepare a handoff"), 390);
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(info(
        QStringLiteral("Review the message and add a note before copying."),
        dialog));

    auto *preview = new QPlainTextEdit(dialog);
    preview->setReadOnly(true);
    preview->setAccessibleName(QStringLiteral("Original message"));
    auto context = QStringLiteral("%1 #%2 · %3\n%4: %5")
                       .arg(message.platform, message.channel,
                            message.sentAt.toLocalTime().toString(Qt::ISODate),
                            message.author, message.text);
    if (const auto url = sourceUrl(message); !url.isEmpty())
    {
        context += QStringLiteral("\nRoom: ") + url;
    }
    if (!message.messageId.isEmpty())
    {
        context += QStringLiteral("\nMessage ID: ") + message.messageId;
    }
    preview->setPlainText(context);
    layout->addWidget(preview, 1);
    auto *note = new QPlainTextEdit(dialog);
    note->setPlaceholderText(QStringLiteral("What should the moderator know?"));
    note->setAccessibleName(QStringLiteral("Handoff note"));
    layout->addWidget(note, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *copy = buttons->addButton(QStringLiteral("Copy handoff"),
                                    QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    QObject::connect(copy, &QPushButton::clicked, dialog, [=] {
        const auto details = note->toPlainText().trimmed().left(4000);
        crossPlatformCopy(details.isEmpty()
                              ? context
                              : context + QStringLiteral("\n\nNote: ") +
                                    details);
        copy->setText(QStringLiteral("Copied"));
    });
    dialog->open();
}

}  // namespace chatterino
