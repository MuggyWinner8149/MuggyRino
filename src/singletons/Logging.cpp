// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/Logging.hpp"

#include "messages/Message.hpp"
#include "singletons/helper/LoggingChannel.hpp"
#include "singletons/Settings.hpp"

#include <QDir>
#include <QStandardPaths>

#include <memory>
#include <utility>

namespace chatterino {

Logging::Logging(Settings &settings)
{
    this->flushTimer_.setInterval(50);
    this->flushTimer_.setSingleShot(true);
    QObject::connect(&this->flushTimer_, &QTimer::timeout, &this->flushTimer_,
                     [this] { this->flushPending(); });

    std::ignore = settings.loggedChannels.delayedItemsChanged.connect(
        [this, &settings]() {
            this->threadGuard.guard();

            this->onlyLogListedChannels.clear();

            for (const auto &loggedChannel :
                 *settings.loggedChannels.readOnly())
            {
                this->onlyLogListedChannels.insert(loggedChannel.channelName());
            }
        });
}

Logging::~Logging()
{
    this->flushTimer_.stop();
    this->flushPending();
}

void Logging::flushPending()
{
    this->threadGuard.guard();
    for (const auto &[platform, channels] : this->loggingChannels_)
    {
        for (const auto &[name, channel] : channels)
        {
            channel->flushPending();
        }
    }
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

    auto &entry = this->loggingChannels_[platformName][channelName];
    if (!entry)
    {
        entry.reset(new LoggingChannel(channelName, platformName));
    }
    entry->addMessage(message, streamID);
    if (!this->flushTimer_.isActive())
    {
        this->flushTimer_.start();
    }
}

void Logging::closeChannel(const QString &channelName,
                           const QString &platformName)
{
    if (platformName.isEmpty())
    {
        return;
    }

    auto platIt = this->loggingChannels_.find(platformName);
    if (platIt == this->loggingChannels_.end())
    {
        return;
    }
    platIt->second.erase(channelName);
}

}
