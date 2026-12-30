// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QString>

#include <optional>

namespace chatterino {

/** A local split's reading position. Does not store a copy of the message. */
struct ChatReadingPosition {
    QString messageId;
    QDateTime timestamp;

    QJsonObject toJson() const
    {
        return {{QStringLiteral("messageId"), this->messageId},
                {QStringLiteral("timestamp"),
                 this->timestamp.toString(Qt::ISODateWithMs)}};
    }

    static std::optional<ChatReadingPosition> fromJson(const QJsonObject &json)
    {
        ChatReadingPosition position{
            json.value(QStringLiteral("messageId")).toString(),
            QDateTime::fromString(
                json.value(QStringLiteral("timestamp")).toString(),
                Qt::ISODateWithMs),
        };
        if (!position.timestamp.isValid() || position.messageId.size() > 256)
        {
            return std::nullopt;
        }
        return position;
    }
};

}  // namespace chatterino
