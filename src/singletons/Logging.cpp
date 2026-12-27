// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/Logging.hpp"

#include "Application.hpp"
#include "messages/Message.hpp"
#include "singletons/helper/LoggingChannel.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/Variant.hpp"

#include <QMetaObject>

#include <map>
#include <memory>
#include <utility>
#include <variant>

namespace chatterino {
namespace {

QString logDirectory(const QString &path)
{
    return path.isEmpty() ? getApp()->getPaths().messageLogDirectory : path;
}

}  // namespace

struct Logging::Command {
    struct Append {
        QString channel;
        QString platform;
        LoggingChannel::Row row;
    };
    struct Close {
        QString channel;
        QString platform;
    };
    struct ChangeDirectory {
        QString path;
    };

    std::variant<Append, Close, ChangeDirectory> data;
};

struct Logging::Writer final : QObject {
    explicit Writer(QString directory)
        : path(std::move(directory))
    {
    }

    void write(const std::vector<Command> &commands)
    {
        for (const auto &command : commands)
        {
            std::visit(
                variant::Overloaded{
                    [this](const Command::Append &append) {
                        auto &channel =
                            this->channels[append.platform][append.channel];
                        if (!channel)
                        {
                            channel = std::make_unique<LoggingChannel>(
                                append.channel, append.platform, this->path);
                        }
                        channel->addMessage(append.row);
                    },
                    [this](const Command::Close &close) {
                        const auto platform =
                            this->channels.find(close.platform);
                        if (platform != this->channels.end())
                        {
                            platform->second.erase(close.channel);
                        }
                    },
                    [this](const Command::ChangeDirectory &change) {
                        this->path = change.path;
                        for (const auto &[platform, channels] : this->channels)
                        {
                            for (const auto &[name, channel] : channels)
                            {
                                channel->changeDirectory(this->path);
                            }
                        }
                    },
                },
                command.data);
        }
        for (const auto &[platform, channels] : this->channels)
        {
            for (const auto &[name, channel] : channels)
            {
                channel->flushPending();
            }
        }
    }

    QString path;
    std::map<QString, std::map<QString, std::unique_ptr<LoggingChannel>>>
        channels;
};

Logging::Logging(Settings &settings)
{
    this->writerThread_.setObjectName(QStringLiteral("Chat log writer"));
    this->flushTimer_.setInterval(50);
    this->flushTimer_.setSingleShot(true);
    QObject::connect(&this->flushTimer_, &QTimer::timeout, &this->flushTimer_,
                     [this] {
                         this->flushPending(false);
                     });

    const auto reloadSelectedChannels = [this, &settings] {
        this->threadGuard.guard();
        this->onlyLogListedChannels.clear();
        for (const auto &channel : *settings.loggedChannels.readOnly())
        {
            this->onlyLogListedChannels.insert(channel.channelName());
        }
    };
    this->settingConnections_.managedConnect(
        settings.loggedChannels.delayedItemsChanged, reloadSelectedChannels);
    reloadSelectedChannels();
    settings.logPath.connect(
        [this](const QString &path) {
            if (this->writer_)
            {
                this->enqueue({Command::ChangeDirectory{logDirectory(path)}},
                              path.size());
                this->sync();
            }
        },
        this->settingConnections_, false);
}

Logging::~Logging()
{
    this->sync();
    if (this->writer_)
    {
        if (this->writer_->thread() != &this->writerThread_)
        {
            delete this->writer_;
        }
        this->writerThread_.quit();
        this->writerThread_.wait();
    }
}

void Logging::ensureWriter()
{
    if (this->writer_)
    {
        return;
    }
    this->writer_ = new Writer(logDirectory(getSettings()->logPath.getValue()));
    this->writerThread_.start();
    if (this->writerThread_.isRunning())
    {
        this->writer_->moveToThread(&this->writerThread_);
        if (this->writer_->thread() == &this->writerThread_)
        {
            QObject::connect(&this->writerThread_, &QThread::finished,
                             this->writer_, &QObject::deleteLater);
        }
    }
}

void Logging::enqueue(Command command, qsizetype textSize)
{
    constexpr qsizetype MAX_BATCH_ITEMS = 512;
    constexpr qsizetype MAX_BATCH_CHARS = 1 << 20;
    this->pendingTextSize_ += textSize;
    this->pending_.push_back(std::move(command));
    if (this->pending_.size() >= MAX_BATCH_ITEMS ||
        this->pendingTextSize_ >= MAX_BATCH_CHARS)
    {
        // One batch may be in flight. Wait when it cannot keep up so that
        // every message is retained without growing the queue indefinitely.
        this->flushPending(this->writerBusy_.load(std::memory_order_acquire));
    }
    else if (!this->flushTimer_.isActive())
    {
        this->flushTimer_.start();
    }
}

void Logging::flushPending(bool wait)
{
    this->threadGuard.guard();
    if (!this->writer_ ||
        (!wait && (this->pending_.empty() ||
                   this->writerBusy_.load(std::memory_order_acquire))))
    {
        return;
    }
    this->flushTimer_.stop();
    this->pendingTextSize_ = 0;
    auto commands = std::exchange(this->pending_, {});
    auto *writer = this->writer_;
    if (writer->thread() == QThread::currentThread())
    {
        writer->write(commands);
        return;
    }
    if (wait)
    {
        QMetaObject::invokeMethod(
            writer,
            [writer, commands = std::move(commands)] {
                writer->write(commands);
            },
            Qt::BlockingQueuedConnection);
        return;
    }
    this->writerBusy_.store(true, std::memory_order_release);
    QMetaObject::invokeMethod(
        writer,
        [this, writer, commands = std::move(commands)] {
            writer->write(commands);
            this->writerBusy_.store(false, std::memory_order_release);
            QMetaObject::invokeMethod(
                &this->flushTimer_,
                [this] {
                    if (!this->flushTimer_.isActive())
                    {
                        this->flushPending(false);
                    }
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

void Logging::addMessage(const QString &channelName, MessagePtr message,
                         const QString &platformName, const QString &streamID)
{
    if (platformName.isEmpty())
    {
        return;
    }

    this->threadGuard.guard();

    if (!getSettings()->enableLogging)
    {
        return;
    }

    if (getSettings()->onlyLogListedChannels)
    {
        if (!this->onlyLogListedChannels.contains(channelName))
        {
            return;
        }
    }

    this->ensureWriter();
    auto row = LoggingChannel::Row::capture(*message, streamID);
    const auto size = row.textSize() + channelName.size() + platformName.size();
    this->enqueue({Command::Append{channelName, platformName, std::move(row)}},
                  size);
}

void Logging::closeChannel(const QString &channelName,
                           const QString &platformName)
{
    if (this->flushTimer_.thread() != QThread::currentThread())
    {
        // An asynchronous reader may release the last shared room reference.
        QMetaObject::invokeMethod(
            &this->flushTimer_,
            [this, channelName, platformName] {
                this->closeChannel(channelName, platformName);
            },
            Qt::QueuedConnection);
        return;
    }
    if (!this->writer_ || platformName.isEmpty())
    {
        return;
    }

    this->enqueue({Command::Close{channelName, platformName}},
                  channelName.size() + platformName.size());
    this->sync();
}

void Logging::sync()
{
    this->flushPending(true);
}
}  // namespace chatterino
