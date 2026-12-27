// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/helper/LoggingChannel.hpp"

#include "common/QLogging.hpp"
#include "messages/Message.hpp"
#include "messages/MessageThread.hpp"
#include "singletons/Settings.hpp"

#include <QDateTime>
#include <QDir>

#include <utility>

namespace {

const QByteArray ENDLINE("\n");

void appendLine(QFile &fileHandle, const QString &line)
{
    assert(fileHandle.isOpen());
    assert(fileHandle.isWritable());

    fileHandle.write(line.toUtf8());
    fileHandle.flush();
}

void bufferLine(QFile &file, const QByteArray &line, bool &pending)
{
    const auto written = file.write(line);
    pending |= written > 0;
    if (written != line.size())
    {
        qCWarning(chatterinoHelper) << "Could not write the complete chat log line";
    }
}

QString generateOpeningString(
    const QDateTime &now = QDateTime::currentDateTime())
{
    QString ret("# Start logging at ");

    ret.append(now.toString("yyyy-MM-dd HH:mm:ss "));
    ret.append(now.timeZoneAbbreviation());
    ret.append(ENDLINE);

    return ret;
}

QString generateClosingString(
    const QDateTime &now = QDateTime::currentDateTime())
{
    QString ret("# Stop logging at ");

    ret.append(now.toString("yyyy-MM-dd HH:mm:ss "));
    ret.append(now.timeZoneAbbreviation());
    ret.append(ENDLINE);

    return ret;
}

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

QString generateDateString(const QDateTime &now)
{
    return now.toString("yyyy-MM-dd");
}

}

namespace chatterino {

LoggingChannel::LoggingChannel(QString _channelName, QString _platform,
                               QString directory)
    : channelName(std::move(_channelName))
    , fileSystemName(filesystemSafeComponent(this->channelName))
    , platform(std::move(_platform))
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
        this->subDirectory = QStringLiteral("Channels") + QDir::separator() +
                             this->fileSystemName;
    }

    this->subDirectory = this->platform[0].toUpper() +
                         this->platform.mid(1).toLower() + QDir::separator() +
                         this->subDirectory;

    this->changeDirectory(std::move(directory));
}

void LoggingChannel::changeDirectory(QString directory)
{
    this->baseDirectory = std::move(directory);
    this->openLogFile(QDateTime::currentDateTime());
    this->currentStreamFileHandle.close();
    this->currentStreamID.clear();
}

LoggingChannel::~LoggingChannel()
{
    this->flushPending();
    if (this->fileHandle.isOpen())
    {
        appendLine(this->fileHandle, generateClosingString());
    }
    this->fileHandle.close();
    this->currentStreamFileHandle.close();
}

void LoggingChannel::flushPending()
{
    if (std::exchange(this->filePending_, false) && !this->fileHandle.flush())
    {
        qCWarning(chatterinoHelper) << "Could not flush the chat log";
    }
    if (std::exchange(this->streamPending_, false) &&
        !this->currentStreamFileHandle.flush())
    {
        qCWarning(chatterinoHelper) << "Could not flush the stream chat log";
    }
}

void LoggingChannel::openLogFile(const QDateTime &date)
{
    this->flushPending();
    this->date_ = date.date();
    this->dateString = generateDateString(date);

    if (this->fileHandle.isOpen())
    {
        this->fileHandle.close();
    }

    QString baseFileName =
        this->fileSystemName + "-" + this->dateString + ".log";

    QString directory =
        this->baseDirectory + QDir::separator() + this->subDirectory;

    if (!QDir().mkpath(directory))
    {
        qCDebug(chatterinoHelper) << "Unable to create logging path";
        return;
    }

    QString fileName = directory + QDir::separator() + baseFileName;
    qCDebug(chatterinoHelper) << "Logging to" << fileName;
    this->fileHandle.setFileName(fileName);

    if (!this->fileHandle.open(QIODevice::Append))
    {
        qCDebug(chatterinoHelper)
            << "Failed to open file" << this->fileHandle.errorString();
        return;
    }

    appendLine(this->fileHandle, generateOpeningString());
}

void LoggingChannel::openStreamLogFile(const QString &streamID)
{
    QDateTime now = QDateTime::currentDateTime();
    this->flushPending();
    this->currentStreamID = streamID;

    if (this->currentStreamFileHandle.isOpen())
    {
        this->currentStreamFileHandle.close();
    }

    QString baseFileName =
        this->fileSystemName + "-" + filesystemSafeComponent(streamID) + ".log";

    QString directory =
        this->baseDirectory + QDir::separator() + this->subDirectory;

    if (!QDir().mkpath(directory))
    {
        qCDebug(chatterinoHelper) << "Unable to create logging path";
        return;
    }

    QString fileName = directory + QDir::separator() + baseFileName;
    qCDebug(chatterinoHelper) << "Logging stream to" << fileName;
    this->currentStreamFileHandle.setFileName(fileName);

    if (!this->currentStreamFileHandle.open(QIODevice::Append))
    {
        qCDebug(chatterinoHelper)
            << "Failed to open file"
            << this->currentStreamFileHandle.errorString();
        return;
    }
    appendLine(this->currentStreamFileHandle, generateOpeningString(now));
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
    if (message.timestamp.date() != this->date_)
    {
        this->openLogFile(message.timestamp);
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

    if (this->fileHandle.isOpen())
    {
        bufferLine(this->fileHandle, encoded, this->filePending_);
    }

    if (!message.streamID.isEmpty())
    {
        if (this->currentStreamID != message.streamID)
        {
            this->openStreamLogFile(message.streamID);
        }

        if (this->currentStreamFileHandle.isOpen())
        {
            bufferLine(this->currentStreamFileHandle, encoded,
                       this->streamPending_);
        }
    }
}
}
