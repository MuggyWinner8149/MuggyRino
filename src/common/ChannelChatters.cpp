// SPDX-FileCopyrightText: 2019 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "common/ChannelChatters.hpp"

#include "common/Channel.hpp"
#include "controllers/ignores/IgnoreController.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "messages/MessageBuilder.hpp"

#include <QColor>

namespace chatterino {

ChannelChatters::ChannelChatters(Channel &channel)
    : channel_(channel)
    , chatterColors_(ChannelChatters::maxChatterColorCount)
{
}

SharedAccessGuard<const ChatterSet> ChannelChatters::accessChatters() const
{
    return this->chatters_.accessConst();
}

void ChannelChatters::addRecentChatter(const QString &user)
{
    auto chatters = this->chatters_.access();
    chatters->addRecentChatter(user);
}

void ChannelChatters::addJoinedUser(const QString &user, bool isMod,
                                   bool isBroadcaster)
{
    this->addPresenceNotice(QStringLiteral("User joined chat: "), user, isMod,
                            isBroadcaster);
}

void ChannelChatters::addPartedUser(const QString &user, bool isMod,
                                   bool isBroadcaster)
{
    this->addPresenceNotice(QStringLiteral("User left chat: "), user, isMod,
                            isBroadcaster);
}

void ChannelChatters::addPresenceNotice(const QString &prefix,
                                       const QString &user, bool isMod,
                                       bool isBroadcaster)
{
    assertInGuiThread();

    if (user.isEmpty() ||
        isIgnoredMessage(IgnoredMessageParameters{
            .message = {},
            .twitchUserID = {},
            .twitchUserLogin = user,
            .isMod = isMod,
            .isBroadcaster = isBroadcaster,
        }))
    {
        return;
    }

    this->channel_.addMessage(
        MessageBuilder::makeListOfUsersMessage(prefix, QStringList{user},
                                               &this->channel_,
                                               {MessageFlag::Collapsed}),
        MessageContext::Original);
}

void ChannelChatters::updateOnlineChatters(
    const std::unordered_set<QString> &usernames)
{
    auto chatters = this->chatters_.access();
    chatters->updateOnlineChatters(usernames);
}

size_t ChannelChatters::colorsSize() const
{
    auto size = this->chatterColors_.access()->size();
    return size;
}

void ChannelChatters::setMentionFlag(MessageElementFlag flag)
{
    this->mentionFlags_ = flag;
}

QColor ChannelChatters::getUserColor(const QString &user) const
{
    const auto chatterColors = this->chatterColors_.access();

    auto lowerUser = user.toLower();

    if (!chatterColors->exists(lowerUser))
    {

        return QColor();
    }

    return QColor::fromRgb(chatterColors->get(lowerUser));
}

void ChannelChatters::setUserColor(const QString &user, const QColor &color)
{
    const auto chatterColors = this->chatterColors_.access();
    chatterColors->put(user.toLower(), color.rgb());
}

}
