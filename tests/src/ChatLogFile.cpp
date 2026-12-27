// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "singletons/helper/ChatLogFile.hpp"

#include "Test.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <memory>
#include <utility>
#include <vector>

using namespace chatterino;

namespace {

class ShortWriteFile : public QFile
{
public:
    qint64 nextWriteLimit = -1;

protected:
    qint64 writeData(const char *data, qint64 size) override
    {
        const auto limit = std::exchange(this->nextWriteLimit, -1);
        return QFile::writeData(data, limit < 0 ? size : qMin(size, limit));
    }
};

QByteArray readFile(const QString &path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

}  // namespace

TEST(ChatLogFileTest, RetriesAWriteAfterCompleteAndPartialEntries)
{
    const QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto name = QStringLiteral("chat.log");
    const auto now = QDateTime::currentDateTime();
    LogRecoveryBudget budget;
    ShortWriteFile file;
    ChatLogFile log(file, budget);
    log.append(name, "initial\n", now);
    log.flush(directory.path(), true, false);
    log.append(name, "first\n", now);
    log.append(name, "second\n", now);
    log.append(name, "third\n", now);

    file.nextWriteLimit = 9;
    log.flush(directory.path(), true, false);
    ASSERT_EQ(budget.waiting, 2);
    ASSERT_TRUE(
        readFile(directory.filePath(name)).endsWith("initial\nfirst\nsec"));

    log.flush(directory.path(), true, true);
    EXPECT_EQ(budget.waiting, 0);
    EXPECT_EQ(budget.skipped, 0);
    EXPECT_FALSE(log.needsRetry());
    const auto bytes = readFile(directory.filePath(name));
    EXPECT_TRUE(bytes.endsWith("initial\nfirst\nsecond\nthird\n"));
    EXPECT_EQ(bytes.count("first\n"), 1);
    EXPECT_EQ(bytes.count("# Start logging"), 1);
}

TEST(ChatLogFileTest, RewritesAnIncompleteEntryWhenItsFileWasReplaced)
{
    const QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto name = QStringLiteral("chat.log");
    const auto path = directory.filePath(name);
    const auto now = QDateTime::currentDateTime();
    LogRecoveryBudget budget;
    ShortWriteFile file;
    ChatLogFile log(file, budget);
    log.append(name, "initial\n", now);
    log.flush(directory.path(), true, false);

    log.append(name, "recover this whole entry\n", now);
    file.nextWriteLimit = 5;
    log.flush(directory.path(), true, false);
    ASSERT_EQ(budget.waiting, 1);
    ASSERT_TRUE(QFile::remove(path));
    {
        QFile replacement(path);
        ASSERT_TRUE(replacement.open(QIODevice::WriteOnly));
        const QByteArray otherEntry("other entry without a newline");
        ASSERT_EQ(replacement.write(otherEntry), otherEntry.size());
    }

    log.flush(directory.path(), true, true);
    EXPECT_FALSE(log.needsRetry());
    EXPECT_EQ(readFile(path),
              "other entry without a newline\nrecover this whole entry\n");
}

TEST(ChatLogFileTest, SeparatesAnIncompleteLineFromTheNextSession)
{
    const QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto name = QStringLiteral("chat.log");
    const auto path = directory.filePath(name);
    {
        QFile previous(path);
        ASSERT_TRUE(previous.open(QIODevice::WriteOnly));
        const QByteArray tornLine("interrupted entry");
        ASSERT_EQ(previous.write(tornLine), tornLine.size());
    }
    LogRecoveryBudget budget;
    QFile file;
    ChatLogFile log(file, budget);
    log.append(name, "new session entry\n", QDateTime::currentDateTime());
    log.flush(directory.path(), true, false);
    const auto bytes = readFile(path);
    EXPECT_TRUE(bytes.startsWith("interrupted entry\n# Start logging at "));
    EXPECT_TRUE(bytes.endsWith("\nnew session entry\n"));
}

TEST(ChatLogFileTest, CapsWaitingEntriesAndMarksTheGapInOrder)
{
    const QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto name = QStringLiteral("chat.log");
    const auto now = QDateTime::currentDateTime();
    LogRecoveryBudget budget;
    QFile file;
    ChatLogFile log(file, budget);
    for (qsizetype index = 0; index < ChatLogFile::MAX_ENTRIES + 3; ++index)
    {
        log.append(name, "chat row " + QByteArray::number(index) + '\n', now);
    }
    log.flush(directory.path(), false, false);
    ASSERT_EQ(budget.waiting, ChatLogFile::MAX_ENTRIES);
    EXPECT_EQ(budget.skipped, 3);

    log.flush(directory.path(), true, true);
    log.append(name, "new chat after recovery\n", now);
    log.flush(directory.path(), true, false);
    const auto bytes = readFile(directory.filePath(name));
    EXPECT_EQ(bytes.count("chat row "), ChatLogFile::MAX_ENTRIES);
    EXPECT_EQ(bytes.count("# Log gap 3 entries skipped"), 1);
    EXPECT_LT(bytes.indexOf("# Log gap "),
              bytes.indexOf("new chat after recovery"));
    EXPECT_FALSE(log.needsRetry());
    EXPECT_EQ(budget.waiting, 0);
}

TEST(ChatLogFileTest, SharesTheByteLimitButStillWritesHealthyLogs)
{
    const QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto name = QStringLiteral("chat.log");
    const auto now = QDateTime::currentDateTime();
    LogRecoveryBudget budget;
    struct BlockedFile {
        explicit BlockedFile(LogRecoveryBudget &budget)
            : log(file, budget)
        {
        }

        QFile file;
        ChatLogFile log;
    };
    std::vector<std::unique_ptr<BlockedFile>> blocked;
    const auto rooms = LogRecoveryBudget::MAX_BYTES / ChatLogFile::MAX_BYTES;
    for (qsizetype index = 0; index <= rooms; ++index)
    {
        auto room = std::make_unique<BlockedFile>(budget);
        room->log.append(name, QByteArray(ChatLogFile::MAX_BYTES, 'a'), now);
        room->log.flush(directory.path(), false, false);
        blocked.push_back(std::move(room));
    }
    EXPECT_EQ(budget.waiting, rooms);
    EXPECT_EQ(budget.bytes, LogRecoveryBudget::MAX_BYTES);
    EXPECT_EQ(budget.skipped, 1);

    QFile file;
    ChatLogFile healthy(file, budget);
    healthy.append(name, "healthy chat\n", now);
    healthy.flush(directory.path(), true, false);
    EXPECT_TRUE(readFile(directory.filePath(name)).endsWith("healthy chat\n"));
    EXPECT_FALSE(healthy.needsRetry());
    blocked.clear();
    EXPECT_EQ(budget.waiting, 0);
    EXPECT_EQ(budget.bytes, 0);
}
