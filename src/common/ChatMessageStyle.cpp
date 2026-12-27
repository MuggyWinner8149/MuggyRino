// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "common/ChatMessageStyle.hpp"

#include "messages/Message.hpp"

#include <QJsonObject>

#include <algorithm>
#include <array>

namespace chatterino {
namespace {

constexpr std::array MATCH_NAMES{
    "chat",    "replies-to-me",  "first-message", "shared-source",
    "chatter", "channel-points", "power-up",      "custom-power-up",
};

bool usesId(ChatStyleMatch match)
{
    return match == ChatStyleMatch::Chatter ||
           match == ChatStyleMatch::SharedSource;
}

bool isTwitchChat(const Message &message)
{
    return message.platform == MessagePlatform::AnyOrTwitch &&
           !message.loginName.isEmpty() &&
           !message.flags.hasAny(MessageFlag::System, MessageFlag::Whisper,
                                 MessageFlag::AutoMod);
}

}  // namespace

bool ChatStyleTarget::sameMatch(const ChatStyleTarget &other) const
{
    return this->match == other.match && this->id == other.id;
}

QString ChatStyleTarget::label() const
{
    switch (this->match)
    {
        case ChatStyleMatch::Chat:
            return QStringLiteral("Twitch chat messages");
        case ChatStyleMatch::RepliesToMe:
            return QStringLiteral("Replies to me");
        case ChatStyleMatch::FirstMessage:
            return QStringLiteral("First-time chatters");
        case ChatStyleMatch::SharedSource:
            return this->name.isEmpty()
                       ? QStringLiteral("Shared Chat room %1").arg(this->id)
                       : QStringLiteral("Shared Chat from %1").arg(this->name);
        case ChatStyleMatch::Chatter:
            return QStringLiteral("Messages from %1")
                .arg(this->name.isEmpty() ? this->id : this->name);
        case ChatStyleMatch::ChannelPoints:
            return QStringLiteral("Channel Points rewards");
        case ChatStyleMatch::PowerUp:
            return QStringLiteral("Bits and Power-ups");
        case ChatStyleMatch::CustomPowerUp:
            return QStringLiteral("Custom Power-up cards");
    }
    return {};
}

bool ChatStyleTarget::matches(const Message &message,
                              const QString &account) const
{
    if (message.platform != MessagePlatform::AnyOrTwitch)
    {
        return false;
    }
    switch (this->match)
    {
        case ChatStyleMatch::Chat:
            return isTwitchChat(message);
        case ChatStyleMatch::RepliesToMe:
            return !account.isEmpty() &&
                   ((message.replyParent && message.replyParent->loginName.compare(account, Qt::CaseInsensitive) == 0) ||
                    (message.replyTargetLogin && message.replyTargetLogin->compare(account, Qt::CaseInsensitive) == 0));
        case ChatStyleMatch::FirstMessage:
            return message.flags.has(MessageFlag::FirstMessage);
        case ChatStyleMatch::SharedSource:
            return !this->id.isEmpty() &&
                   message.sharedChatSourceId == this->id;
        case ChatStyleMatch::Chatter:
            return isTwitchChat(message) && !this->id.isEmpty() &&
                   message.userID == this->id;
        case ChatStyleMatch::ChannelPoints:
            return message.flags.hasAny(MessageFlag::RedeemedChannelPointReward,
                                        MessageFlag::RedeemedHighlight) &&
                   !message.flags.has(MessageFlag::TwitchPowerUp);
        case ChatStyleMatch::PowerUp:
            return message.flags.hasAny(MessageFlag::TwitchPowerUp,
                                        MessageFlag::GigantifiedEmote,
                                        MessageFlag::CheerMessage);
        case ChatStyleMatch::CustomPowerUp:
            return message.flags.has(MessageFlag::CustomPowerUp);
    }
    return false;
}

bool ChatMessageStyle::hasAppearance() const
{
    return !this->fontFamily.isEmpty() || this->textColor.isValid() ||
           this->accent.isValid() || this->textScale != 100 ||
           this->spacing != 0 || this->stillEmotes || this->playAlert;
}

std::vector<ChatStyleTarget> chatStyleTargets(const Message &message,
                                              const QString &account)
{
    std::vector<ChatStyleTarget> targets;
    for (const auto kind :
         {ChatStyleMatch::RepliesToMe, ChatStyleMatch::FirstMessage,
          ChatStyleMatch::SharedSource, ChatStyleMatch::ChannelPoints,
          ChatStyleMatch::PowerUp, ChatStyleMatch::CustomPowerUp,
          ChatStyleMatch::Chatter, ChatStyleMatch::Chat})
    {
        ChatStyleTarget target{kind, {}, {}};
        if (kind == ChatStyleMatch::SharedSource)
        {
            target.id = message.sharedChatSourceId;
        }
        else if (kind == ChatStyleMatch::Chatter)
        {
            target.id = message.userID;
            target.name = message.displayName.isEmpty() ? message.loginName
                                                        : message.displayName;
        }
        if (target.matches(message, account))
        {
            targets.push_back(std::move(target));
        }
    }
    return targets;
}

ChatMessageStyles readChatMessageStyles(const QJsonArray &array)
{
    ChatMessageStyles result;
    for (const auto &item : array)
    {
        const auto obj = item.toObject();
        const auto kind = obj.value("match").toString();
        const auto found =
            std::ranges::find_if(MATCH_NAMES, [&](const char *key) {
                return kind == QLatin1StringView(key);
            });
        if (found == MATCH_NAMES.end())
        {
            continue;
        }
        const auto match =
            static_cast<ChatStyleMatch>(found - MATCH_NAMES.begin());
        ChatStyleTarget target{
            match,
            usesId(match) ? obj.value("id").toString().left(64) : QString{},
            obj.value("name").toString().left(80)};
        if (usesId(match) && target.id.isEmpty())
        {
            continue;
        }
        ChatMessageStyle style{
            .target = std::move(target),
            .fontFamily = obj.value("font").toString().left(96),
            .textColor = QColor(obj.value("textColor").toString()),
            .accent = QColor(obj.value("accent").toString()),
            .textScale = std::clamp(obj.value("scale").toInt(100), 80, 160),
            .spacing = std::clamp(obj.value("spacing").toInt(), 0, 10),
            .stillEmotes = obj.value("still").toBool(),
            .playAlert = obj.value("alert").toBool(),
        };
        if (style.hasAppearance())
        {
            std::erase_if(result, [&](const auto &old) {
                return old.target.sameMatch(style.target);
            });
            result.push_back(std::move(style));
        }
        if (result.size() >= MAX_CHAT_MESSAGE_STYLES)
        {
            break;
        }
    }
    return result;
}

QJsonArray writeChatMessageStyles(const ChatMessageStyles &styles)
{
    QJsonArray result;
    for (const auto &style : styles)
    {
        const auto target = static_cast<size_t>(style.target.match);
        result.append(QJsonObject{
            {"match", QString::fromLatin1(MATCH_NAMES.at(target))},
            {"id", style.target.id},
            {"name", style.target.name},
            {"font", style.fontFamily},
            {"textColor",
             style.textColor.isValid() ? style.textColor.name() : QString{}},
            {"accent",
             style.accent.isValid() ? style.accent.name() : QString{}},
            {"scale", style.textScale},
            {"spacing", style.spacing},
            {"still", style.stillEmotes},
            {"alert", style.playAlert},
        });
    }
    return result;
}

}  // namespace chatterino
