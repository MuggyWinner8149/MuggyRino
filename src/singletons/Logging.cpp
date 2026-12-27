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

#include <QFileInfo>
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
    struct ChannelLog {
        std::unique_ptr<LoggingChannel> log;
        bool closed = false;
    };

    explicit Writer(QString directory)
        : path(std::move(directory))
    {
    }

    LogRecoveryStatus write(const std::vector<Command> &commands, bool retryNow)
    {
        if (this->paused)
        {
            // Save the earlier messages and any gap before admitting new rows.
            this->flushFiles(retryNow);
        }
        for (const auto &command : commands)
        {
            std::visit(
                variant::Overloaded{
                    [this](const Command::Append &append) {
                        auto &channel =
                            this->channels[append.platform][append.channel];
                        if (!channel.log)
                        {
                            channel.log = std::make_unique<LoggingChannel>(
                                append.channel, append.platform, this->path,
                                this->budget);
                        }
                        channel.closed = false;
                        channel.log->addMessage(append.row);
                    },
                    [this](const Command::Close &close) {
                        const auto platform =
                            this->channels.find(close.platform);
                        if (platform != this->channels.end())
                        {
                            const auto channel =
                                platform->second.find(close.channel);
                            if (channel != platform->second.end())
                            {
                                channel->second.closed = true;
                            }
                        }
                    },
                    [this](const Command::ChangeDirectory &change) {
                        this->flushFiles(false);
                        this->path = change.path;
                        this->directorySeen = false;
                        for (const auto &[platform, channels] : this->channels)
                        {
                            for (const auto &[name, channel] : channels)
                            {
                                channel.log->changeDirectory(this->path);
                            }
                        }
                    },
                },
                command.data);
        }
        this->flushFiles(false);
        return {this->budget.waiting, this->budget.skipped, this->paused};
    }

    void flushFiles(bool retryNow)
    {
        const bool present = QFileInfo(this->path).isDir();
        const bool canOpen = present || !this->directorySeen;
        this->directorySeen |= present;
        this->paused = false;
        qsizetype closedWithOnlyGap = 0;
        for (auto &[platform, channels] : this->channels)
        {
            std::erase_if(channels, [&](const auto &entry) {
                const auto &channel = entry.second;
                channel.log->flushPending(canOpen, retryNow);
                const bool pending = channel.log->needsRetry();
                if (channel.closed && !pending)
                {
                    return true;
                }
                if (channel.closed && !channel.log->hasQueuedMessages() &&
                    ++closedWithOnlyGap > LogRecoveryBudget::MAX_ENTRIES)
                {
                    return true;
                }
                this->paused |= pending;
                return false;
            });
        }
        std::erase_if(this->channels, [](const auto &entry) {
            return entry.second.empty();
        });
    }

    QString path;
    bool directorySeen = false;
    bool paused = false;
    LogRecoveryBudget budget;
    std::map<QString, std::map<QString, ChannelLog>> channels;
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
    this->retryTimer_.setInterval(LogRecoveryBudget::RETRY_DELAY_MS);
    this->retryTimer_.setTimerType(Qt::PreciseTimer);
    this->retryTimer_.setSingleShot(true);
    QObject::connect(&this->retryTimer_, &QTimer::timeout, &this->retryTimer_,
                     [this] {
                         this->requestRetry(false);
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
        (!wait && ((this->pending_.empty() && !this->retryPending_) ||
                   this->writerBusy_.load(std::memory_order_acquire))))
    {
        return;
    }
    this->flushTimer_.stop();
    this->pendingTextSize_ = 0;
    this->retryPending_ = false;
    const bool force = std::exchange(this->forceRetry_, false);
    const auto generation = ++this->nextGeneration_;
    auto commands = std::exchange(this->pending_, {});
    auto *writer = this->writer_;
    if (writer->thread() == QThread::currentThread())
    {
        this->publishRecovery(generation, writer->write(commands, force));
        return;
    }
    if (wait)
    {
        LogRecoveryStatus status;
        QMetaObject::invokeMethod(
            writer,
            [writer, &status, force, commands = std::move(commands)] {
                status = writer->write(commands, force);
            },
            Qt::BlockingQueuedConnection);
        this->publishRecovery(generation, status);
        return;
    }
    this->writerBusy_.store(true, std::memory_order_release);
    QMetaObject::invokeMethod(
        writer,
        [this, writer, generation, force, commands = std::move(commands)] {
            const auto status = writer->write(commands, force);
            this->writerBusy_.store(false, std::memory_order_release);
            QMetaObject::invokeMethod(
                &this->flushTimer_,
                [this, generation, status] {
                    this->publishRecovery(generation, status);
                    if (!this->flushTimer_.isActive())
                    {
                        this->flushPending(false);
                    }
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

void Logging::requestRetry(bool force)
{
    this->threadGuard.guard();
    if (this->recovery_.paused)
    {
        this->retryPending_ = true;
        this->forceRetry_ |= force;
        this->flushPending(false);
    }
}

void Logging::publishRecovery(quint64 generation, LogRecoveryStatus status)
{
    if (generation <= this->reportedGeneration_)
    {
        return;
    }
    this->reportedGeneration_ = generation;
    if (!status.paused)
    {
        this->retryTimer_.stop();
    }
    else if (!this->retryTimer_.isActive())
    {
        this->retryTimer_.start();
    }
    if (status != this->recovery_)
    {
        this->recovery_ = status;
        this->recoveryChanged.invoke(this->recovery_);
    }
}

LogRecoveryStatus Logging::recoveryStatus() const
{
    return this->recovery_;
}

void Logging::retrySaving()
{
    this->requestRetry(true);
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
