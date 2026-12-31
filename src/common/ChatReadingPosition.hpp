// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>

#include <optional>

namespace chatterino {

/** A local split's reading position. Does not store a copy of the message. */
struct ChatReadingPosition {
    QString messageId;
    QDateTime timestamp;
    qint64 archiveEnd = -1;
    QByteArray archiveDigest{};

    QJsonObject toJson() const
    {
        QJsonObject json{{QStringLiteral("messageId"), this->messageId},
                         {QStringLiteral("timestamp"),
                          this->timestamp.toString(Qt::ISODateWithMs)}};
        if (this->archiveEnd > 0 && !this->archiveDigest.isEmpty())
        {
            json.insert(QStringLiteral("archiveEnd"),
                        QString::number(this->archiveEnd));
            json.insert(QStringLiteral("archiveDigest"),
                        QString::fromLatin1(this->archiveDigest.toHex()));
        }
        return json;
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
        bool haveOffset = false;
        const auto end = json.value(QStringLiteral("archiveEnd"))
                             .toString()
                             .toLongLong(&haveOffset);
        const auto digest =
            json.value(QStringLiteral("archiveDigest")).toString();
        static const QRegularExpression sha256(
            QStringLiteral("^[0-9a-f]{64}$"));
        if (haveOffset && end > 0 && sha256.match(digest).hasMatch())
        {
            position.archiveEnd = end;
            position.archiveDigest = QByteArray::fromHex(digest.toLatin1());
        }
        return position;
    }
};

}  // namespace chatterino
