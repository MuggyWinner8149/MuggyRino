// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QString>

#include <deque>
#include <optional>

class QFile;

namespace chatterino {

// Shared by all the files written by one chat logger.
struct LogRecoveryBudget {
    static constexpr qsizetype MAX_ENTRIES = 4096;
    static constexpr qsizetype MAX_BYTES = 4 * 1024 * 1024;
    static constexpr int RETRY_DELAY_MS = 5000;

    bool retain(qsizetype bytes);
    void release(qsizetype bytes);

    qsizetype waiting = 0;
    qsizetype bytes = 0;
    quint64 skipped = 0;
};

class ChatLogFile
{
public:
    static constexpr qsizetype MAX_ENTRIES = 256;
    static constexpr qsizetype MAX_BYTES = 256 * 1024;

    ChatLogFile(QFile &file, LogRecoveryBudget &budget);
    ~ChatLogFile();

    ChatLogFile(const ChatLogFile &) = delete;
    ChatLogFile &operator=(const ChatLogFile &) = delete;

    void append(QString name, QByteArray text, QDateTime time);
    void flush(const QString &directory, bool directoryPresent, bool retryNow);
    void changeDirectory();
    void finishSession();
    bool needsRetry() const;
    bool hasQueuedMessages() const;

private:
    enum class Kind { Message, Opening, Marker };

    struct Entry {
        QString name;
        QByteArray text;
        QDateTime time;
        Kind kind = Kind::Message;
        bool retained = false;
    };

    struct Gap {
        QString name;
        QDateTime first;
        QDateTime last;
        quint64 count = 0;
    };

    struct PartialWrite {
        qint64 position = 0;
        qsizetype bytes = 0;
    };

    bool open(const QString &directory, const QString &name);
    bool writeBatch();
    void retainPending();
    void release(const Entry &entry);
    void recordGap(const QString &name, const QDateTime &time);

    QFile &file_;
    LogRecoveryBudget &budget_;
    std::deque<Entry> pending_;
    std::optional<Gap> gap_;
    QString sessionPath_;
    PartialWrite partial_;
    QDeadlineTimer retryAfter_;
    qsizetype retained_ = 0;
    qsizetype retainedBytes_ = 0;
};

}  // namespace chatterino
