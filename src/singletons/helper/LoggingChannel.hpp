// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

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

    LoggingChannel(QString channelName, QString platform, QString directory);
    ~LoggingChannel();

    LoggingChannel(const LoggingChannel &) = delete;
    LoggingChannel &operator=(const LoggingChannel &) = delete;

    LoggingChannel(LoggingChannel &&) = delete;
    LoggingChannel &operator=(LoggingChannel &&) = delete;

    void addMessage(const Row &message);
    void changeDirectory(QString directory);
    void flushPending();

private:
    void openLogFile(const QDateTime &date);
    void openStreamLogFile(const QString &streamID);

    const QString channelName;
    const QString fileSystemName;
    const QString platform;
    QString baseDirectory;
    QString subDirectory;

    QFile fileHandle;
    QFile currentStreamFileHandle;
    bool filePending_ = false;
    bool streamPending_ = false;
    QString currentStreamID;

    QString dateString;
    QDate date_;
};

}
