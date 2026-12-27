// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QColor>
#include <QJsonArray>
#include <QString>

#include <vector>

namespace chatterino {

struct Message;

enum class ChatStyleMatch {
    Chat,
    RepliesToMe,
    FirstMessage,
    SharedSource,
    Chatter,
    ChannelPoints,
    PowerUp,
    CustomPowerUp,
};

struct ChatStyleTarget {
    ChatStyleMatch match = ChatStyleMatch::Chat;
    QString id;
    QString name;

    bool sameMatch(const ChatStyleTarget &other) const;
    QString label() const;
    bool matches(const Message &message, const QString &account) const;
};

struct ChatMessageStyle {
    ChatStyleTarget target;
    QString fontFamily;
    QColor textColor;
    QColor accent;
    int textScale = 100;
    int spacing = 0;
    bool stillEmotes = false;
    bool playAlert = false;

    bool hasAppearance() const;
};

using ChatMessageStyles = std::vector<ChatMessageStyle>;
inline constexpr size_t MAX_CHAT_MESSAGE_STYLES = 64;

std::vector<ChatStyleTarget> chatStyleTargets(const Message &message,
                                              const QString &account);
ChatMessageStyles readChatMessageStyles(const QJsonArray &array);
QJsonArray writeChatMessageStyles(const ChatMessageStyles &styles);

}  // namespace chatterino
