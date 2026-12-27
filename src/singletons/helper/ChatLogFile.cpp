// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "singletons/helper/ChatLogFile.hpp"

#include "common/QLogging.hpp"

#include <QDir>
#include <QFile>

#include <utility>

namespace chatterino {
namespace {

constexpr qsizetype MAX_WRITE_BYTES = 1024 * 1024;

QByteArray sessionMarker(QStringView action)
{
    const auto now = QDateTime::currentDateTime();
    return QStringLiteral("# %1 logging at %2 %3\n")
        .arg(action.toString(),
             now.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
             now.timeZoneAbbreviation())
        .toUtf8();
}

}  // namespace

bool LogRecoveryBudget::retain(qsizetype size)
{
    if (this->waiting >= MAX_ENTRIES || size > MAX_BYTES - this->bytes)
    {
        return false;
    }
    ++this->waiting;
    this->bytes += size;
    return true;
}

void LogRecoveryBudget::release(qsizetype size)
{
    --this->waiting;
    this->bytes -= size;
}

ChatLogFile::ChatLogFile(QFile &file, LogRecoveryBudget &budget)
    : file_(file)
    , budget_(budget)
{
}

ChatLogFile::~ChatLogFile()
{
    for (const auto &entry : this->pending_)
    {
        this->release(entry);
    }
}

void ChatLogFile::append(QString name, QByteArray text, QDateTime time)
{
    if (this->gap_)
    {
        this->recordGap(name, time);
        return;
    }
    this->pending_.push_back(
        {std::move(name), std::move(text), std::move(time)});
}

void ChatLogFile::flush(const QString &directory, bool directoryPresent,
                        bool retryNow)
{
    if (!directoryPresent)
    {
        this->file_.close();
    }
    else if (retryNow || this->retryAfter_.hasExpired())
    {
        while (this->needsRetry())
        {
            if (this->pending_.empty())
            {
                auto gap = *std::exchange(this->gap_, std::nullopt);
                auto text =
                    QStringLiteral(
                        "\n# Log gap %1 entries skipped from %2 to %3\n")
                        .arg(gap.count)
                        .arg(gap.first.toString(Qt::ISODateWithMs),
                             gap.last.toString(Qt::ISODateWithMs))
                        .toUtf8();
                this->pending_.push_back({std::move(gap.name), std::move(text),
                                          gap.first, Kind::Marker});
            }
            if (!this->open(directory, this->pending_.front().name) ||
                !this->writeBatch())
            {
                this->file_.close();
                this->retryAfter_.setRemainingTime(
                    LogRecoveryBudget::RETRY_DELAY_MS, Qt::PreciseTimer);
                break;
            }
        }
        if (!this->needsRetry())
        {
            this->retryAfter_ = {};
        }
    }
    this->retainPending();
}

void ChatLogFile::changeDirectory()
{
    this->file_.close();
    this->sessionPath_.clear();
    this->partial_ = {};
    this->retryAfter_ = {};
}

void ChatLogFile::finishSession()
{
    if (this->file_.isOpen() && !this->needsRetry())
    {
        this->file_.write(sessionMarker(u"Stop"));
    }
}

bool ChatLogFile::needsRetry() const
{
    return !this->pending_.empty() || this->gap_.has_value();
}

bool ChatLogFile::hasQueuedMessages() const
{
    return this->retained_ != 0;
}

bool ChatLogFile::open(const QString &directory, const QString &name)
{
    const auto path = directory + u'/' + name;
    if (this->file_.isOpen() && this->sessionPath_ == path)
    {
        return true;
    }
    this->file_.close();
    if (!QDir().mkpath(directory))
    {
        qCDebug(chatterinoHelper) << "Unable to create logging path";
        return false;
    }

    this->file_.setFileName(path);
    // Account for the bytes returned by the filesystem directly. A Qt write
    // buffer would defer errors and make the accepted prefix ambiguous.
    if (!this->file_.open(QIODevice::Append | QIODevice::Unbuffered))
    {
        qCDebug(chatterinoHelper)
            << "Failed to open log file" << this->file_.errorString();
        return false;
    }

    const QString fileName = name;
    const auto time = this->pending_.front().time;
    const bool newSession = this->sessionPath_ != path;
    bool separateOldTail = false;
    if (this->partial_.bytes > 0 || newSession)
    {
        // A file may be replaced while the destination is offline. Continue
        // a short write only when its exact prefix is still at the end.
        QFile check(path);
        const auto size = this->file_.size();
        const bool readable = check.open(QIODevice::ReadOnly);
        const bool canResume =
            this->partial_.bytes > 0 && readable &&
            size == this->partial_.position + this->partial_.bytes &&
            check.seek(this->partial_.position) &&
            check.read(this->partial_.bytes) ==
                this->pending_.front().text.left(this->partial_.bytes);
        if (!canResume)
        {
            this->partial_ = {};
            separateOldTail = size > 0 && (!readable || !check.seek(size - 1) ||
                                           check.read(1) != "\n");
        }
    }
    if (newSession && this->pending_.front().kind != Kind::Opening)
    {
        this->pending_.push_front(
            {fileName, sessionMarker(u"Start"), time, Kind::Opening});
    }
    if (separateOldTail)
    {
        this->pending_.push_front({fileName, "\n", time, Kind::Marker});
    }
    this->sessionPath_ = path;
    return true;
}

bool ChatLogFile::writeBatch()
{
    const auto name = this->pending_.front().name;
    QByteArray batch;
    auto offset = this->partial_.bytes;
    for (const auto &entry : this->pending_)
    {
        if (entry.name != name || batch.size() >= MAX_WRITE_BYTES)
        {
            break;
        }
        batch.append(QByteArrayView(entry.text).sliced(offset));
        offset = 0;
    }
    const auto written = this->file_.write(batch);
    auto accepted = this->partial_.bytes + qMax<qint64>(written, 0);
    while (!this->pending_.empty() && this->pending_.front().name == name &&
           accepted >= this->pending_.front().text.size())
    {
        accepted -= this->pending_.front().text.size();
        this->release(this->pending_.front());
        this->pending_.pop_front();
    }
    if (written == batch.size() || written > 0)
    {
        this->partial_ = {this->file_.pos() - accepted, accepted};
    }
    if (written != batch.size())
    {
        qCWarning(chatterinoHelper)
            << "Chat log write paused" << this->file_.errorString();
        return false;
    }
    return true;
}

void ChatLogFile::retainPending()
{
    for (auto it = this->pending_.begin(); it != this->pending_.end(); ++it)
    {
        if (it->kind != Kind::Message || it->retained)
        {
            continue;
        }
        const auto size = it->text.size();
        if (this->retained_ < MAX_ENTRIES &&
            size <= MAX_BYTES - this->retainedBytes_ &&
            this->budget_.retain(size))
        {
            it->retained = true;
            ++this->retained_;
            this->retainedBytes_ += size;
            continue;
        }

        // Keep the oldest entries. A single marker follows the saved prefix.
        if (it == this->pending_.begin())
        {
            this->partial_ = {};
        }
        for (auto lost = it; lost != this->pending_.end(); ++lost)
        {
            this->recordGap(lost->name, lost->time);
        }
        this->pending_.erase(it, this->pending_.end());
        return;
    }
}

void ChatLogFile::release(const Entry &entry)
{
    if (entry.retained)
    {
        --this->retained_;
        this->retainedBytes_ -= entry.text.size();
        this->budget_.release(entry.text.size());
    }
}

void ChatLogFile::recordGap(const QString &name, const QDateTime &time)
{
    if (!this->gap_)
    {
        this->gap_ = Gap{name, time, time};
    }
    this->gap_->last = time;
    ++this->gap_->count;
    ++this->budget_.skipped;
}

}  // namespace chatterino
