// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/QStringHash.hpp"
#include "util/ThreadGuard.hpp"

#include <pajlada/signals/signal.hpp>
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

struct LogRecoveryStatus {
    qsizetype waiting = 0;
    quint64 skipped = 0;
    bool paused = false;

    bool operator==(const LogRecoveryStatus &) const = default;
};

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
    virtual LogRecoveryStatus recoveryStatus() const
    {
        return {};
    }
    virtual void retrySaving()
    {
    }

    pajlada::Signals::Signal<const LogRecoveryStatus &> recoveryChanged;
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
    LogRecoveryStatus recoveryStatus() const override;
    void retrySaving() override;

private:
    struct Command;
    struct Writer;

    void ensureWriter();
    void enqueue(Command command, qsizetype textSize);
    void flushPending(bool wait);
    void requestRetry(bool force);
    void publishRecovery(quint64 generation, LogRecoveryStatus status);

    std::unordered_set<QString> onlyLogListedChannels;
    std::vector<Command> pending_;
    qsizetype pendingTextSize_ = 0;
    std::atomic_bool writerBusy_ = false;
    QThread writerThread_;
    Writer *writer_ = nullptr;
    pajlada::Signals::SignalHolder settingConnections_;
    QTimer flushTimer_;
    QTimer retryTimer_;
    LogRecoveryStatus recovery_;
    quint64 nextGeneration_ = 0;
    quint64 reportedGeneration_ = 0;
    bool retryPending_ = false;
    bool forceRetry_ = false;
    ThreadGuard threadGuard;
};

}  // namespace chatterino
