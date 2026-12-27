// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/helper/LoggingChannel.hpp"

#include "messages/Message.hpp"
#include "messages/MessageThread.hpp"
#include "singletons/Settings.hpp"

#include <QDateTime>

#include <utility>

namespace {

const QByteArray ENDLINE("\n");

QString filesystemSafeComponent(const QString &value)
{
    QString result;
    result.reserve(value.size());

    static const auto invalidCharacters = QStringLiteral("<>:\"/\\|?*%");
    for (qsizetype index = 0; index < value.size(); ++index)
    {
        const auto character = value.at(index);
        const bool invalid = character.unicode() < 0x20 ||
                             invalidCharacters.contains(character) ||
                             (index == value.size() - 1 &&
                              (character == u'.' || character == u' '));
        if (invalid)
        {
            result += u'%';
            result += QString::number(character.unicode(), 16)
                          .rightJustified(4, u'0')
                          .toUpper();
        }
        else
        {
            result += character;
        }
    }

    if (result.isEmpty())
    {
        return QStringLiteral("_");
    }

    const auto deviceName = result.section(u'.', 0, 0).toUpper();
    if (deviceName == QStringLiteral("CON") ||
        deviceName == QStringLiteral("PRN") ||
        deviceName == QStringLiteral("AUX") ||
        deviceName == QStringLiteral("NUL") ||
        (deviceName.size() == 4 &&
         (deviceName.startsWith(QStringLiteral("COM")) ||
          deviceName.startsWith(QStringLiteral("LPT"))) &&
         deviceName.at(3) >= u'1' && deviceName.at(3) <= u'9'))
    {
        result.prepend(u'_');
    }

    return result;
}

}  // namespace

namespace chatterino {

LoggingChannel::LoggingChannel(QString _channelName, QString _platform,
                               QString directory, LogRecoveryBudget &budget)
    : channelName(std::move(_channelName))
    , fileSystemName(filesystemSafeComponent(this->channelName))
    , dailyLog_(this->dailyFile_, budget)
    , streamLog_(this->streamFile_, budget)
{
    if (this->channelName.startsWith("/whispers"))
    {
        this->subDirectory = "Whispers";
    }
    else if (this->channelName.startsWith("/mentions"))
    {
        this->subDirectory = "Mentions";
    }
    else if (this->channelName.startsWith("/live"))
    {
        this->subDirectory = "Live";
    }
    else if (this->channelName.startsWith("/automod"))
    {
        this->subDirectory = "AutoMod";
    }
    else if (this->channelName.startsWith("/activity"))
    {
        this->subDirectory = "Activity";
    }
    else
    {
        this->subDirectory = QStringLiteral("Channels/") + this->fileSystemName;
    }

    this->subDirectory = _platform[0].toUpper() + _platform.mid(1).toLower() +
                         u'/' + this->subDirectory;
    this->directory_ = std::move(directory) + u'/' + this->subDirectory;
}

void LoggingChannel::changeDirectory(QString directory)
{
    this->directory_ = std::move(directory) + u'/' + this->subDirectory;
    this->dailyLog_.changeDirectory();
    this->streamLog_.changeDirectory();
}

LoggingChannel::~LoggingChannel()
{
    this->dailyLog_.finishSession();
}

void LoggingChannel::flushPending(bool directoryPresent, bool retryNow)
{
    this->dailyLog_.flush(this->directory_, directoryPresent, retryNow);
    this->streamLog_.flush(this->directory_, directoryPresent, retryNow);
}

bool LoggingChannel::needsRetry() const
{
    return this->dailyLog_.needsRetry() || this->streamLog_.needsRetry();
}

bool LoggingChannel::hasQueuedMessages() const
{
    return this->dailyLog_.hasQueuedMessages() ||
           this->streamLog_.hasQueuedMessages();
}

LoggingChannel::Row LoggingChannel::Row::capture(const Message &message,
                                                 const QString &streamID)
{
    const auto *settings = getSettings();
    Row row{
        .timestamp = settings->tryUseTwitchTimestamps &&
                             !message.serverReceivedTime.isNull()
                         ? message.serverReceivedTime
                         : QDateTime::currentDateTime(),
        .timestampFormat = settings->logTimestampFormat.getValue(),
        .login = message.loginName,
        .localizedName = message.localizedName,
        .text = message.messageText,
        .header = message.getHeaderText(),
        .sourceChannel = message.channelName,
        .streamID = settings->separatelyStoreStreamLogs ? streamID : QString{},
    };
    if (message.flags.has(MessageFlag::ReplyMessage) &&
        settings->stripReplyMention && !settings->hideReplyContext)
    {
        if (message.replyParent)
        {
            row.replyAuthor = message.replyParent->loginName;
        }
        else if (message.replyThread)
        {
            row.replyAuthor = message.replyThread->root()->loginName;
        }
    }
    return row;
}

qsizetype LoggingChannel::Row::textSize() const
{
    return this->timestampFormat.size() + this->login.size() +
           this->localizedName.size() + this->text.size() +
           this->header.size() + this->sourceChannel.size() +
           this->replyAuthor.size() + this->streamID.size();
}

void LoggingChannel::addMessage(const Row &message)
{
    if (this->dailyName_.isEmpty() || message.timestamp.date() != this->date_)
    {
        this->date_ = message.timestamp.date();
        this->dailyName_ = this->fileSystemName + u'-' +
                           this->date_.toString(Qt::ISODate) + ".log";
    }

    QString str;
    if (this->channelName.startsWith("/mentions") ||
        this->channelName.startsWith("/automod") ||
        this->channelName.startsWith("/activity"))
    {
        str.append("#" + message.sourceChannel + " ");
    }

    if (message.timestampFormat != "Disable")
    {
        str.append('[');
        str.append(message.timestamp.toString(message.timestampFormat));
        str.append("] ");
    }

    QString messageText;
    if (message.login.isEmpty())
    {
        messageText = message.text;
    }
    else
    {
        if (message.localizedName.isEmpty())
        {
            messageText = message.login + ": " + message.text;
        }
        else
        {
            messageText = message.localizedName + " " + message.login + ": " +
                          message.text;
        }
    }

    if (!message.replyAuthor.isEmpty())
    {
        qsizetype colonIndex = messageText.indexOf(':');
        if (colonIndex != -1)
        {
            messageText.insert(colonIndex + 1, " @" + message.replyAuthor);
        }
    }
    if (!message.header.isEmpty())
    {
        const auto prefix = str;
        str.append(message.header);
        str.append(ENDLINE);
        str.append(prefix);
    }
    str.append(messageText);
    str.append(ENDLINE);
    const auto encoded = str.toUtf8();

    this->dailyLog_.append(this->dailyName_, encoded, message.timestamp);
    if (!message.streamID.isEmpty())
    {
        if (message.streamID != this->streamID_)
        {
            this->streamID_ = message.streamID;
            this->streamName_ = this->fileSystemName + u'-' +
                                filesystemSafeComponent(message.streamID) +
                                ".log";
        }
        this->streamLog_.append(this->streamName_, encoded, message.timestamp);
    }
}

}  // namespace chatterino
