// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/QStringHash.hpp"
#include "util/ThreadGuard.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QString>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <memory>
#include <unordered_set>
#include <vector>

namespace chatterino {

class Settings;
struct Message;
using MessagePtr = std::shared_ptr<const Message>;

class ILogging
{
public:
    virtual ~ILogging() = default;

    virtual void addMessage(const QString &channelName, MessagePtr message,
                            const QString &platformName,
                            const QString &streamID) = 0;

    virtual void closeChannel(const QString &channelName,
                              const QString &platformName) = 0;
    virtual void sync()
    {
    }
};

class Logging : public ILogging
{
public:
    Logging(Settings &settings);
    ~Logging() override;

    void addMessage(const QString &channelName, MessagePtr message,
                    const QString &platformName,
                    const QString &streamID) override;

    void closeChannel(const QString &channelName,
                      const QString &platformName) override;
    void sync() override;

private:
    struct Command;
    struct Writer;

    void ensureWriter();
    void enqueue(Command command, qsizetype textSize);
    void flushPending(bool wait);

    std::unordered_set<QString> onlyLogListedChannels;
    std::vector<Command> pending_;
    qsizetype pendingTextSize_ = 0;
    std::atomic_bool writerBusy_ = false;
    QThread writerThread_;
    Writer *writer_ = nullptr;
    pajlada::Signals::SignalHolder settingConnections_;
    QTimer flushTimer_;
    ThreadGuard threadGuard;
};

}
