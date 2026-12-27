// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "singletons/helper/ChatLogFile.hpp"

#include <QDateTime>
#include <QFile>
#include <QString>

namespace chatterino {

struct Message;

class LoggingChannel
{
public:
    struct Row {
        QDateTime timestamp;
        QString timestampFormat;
        QString login;
        QString localizedName;
        QString text;
        QString header;
        QString sourceChannel;
        QString replyAuthor;
        QString streamID;

        static Row capture(const Message &message, const QString &streamID);
        qsizetype textSize() const;
    };

    LoggingChannel(QString channelName, QString platform, QString directory,
                   LogRecoveryBudget &budget);
    ~LoggingChannel();

    LoggingChannel(const LoggingChannel &) = delete;
    LoggingChannel &operator=(const LoggingChannel &) = delete;

    LoggingChannel(LoggingChannel &&) = delete;
    LoggingChannel &operator=(LoggingChannel &&) = delete;

    void addMessage(const Row &message);
    void changeDirectory(QString directory);
    void flushPending(bool directoryPresent = true, bool retryNow = false);
    bool needsRetry() const;
    bool hasQueuedMessages() const;

private:
    const QString channelName;
    const QString fileSystemName;
    QString subDirectory;
    QString directory_;

    QFile dailyFile_;
    QFile streamFile_;
    ChatLogFile dailyLog_;
    ChatLogFile streamLog_;
    QDate date_;
    QString dailyName_;
    QString streamID_;
    QString streamName_;
};

}  // namespace chatterino
