// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/StorageReview.hpp"

#include "Test.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QTemporaryDir>

using namespace chatterino;

TEST(StorageReview, StorageCleanupSkipsUnknownFilesAndChangedLogs)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    auto cache = profile.filePath(QStringLiteral("Cache"));
    auto logs = profile.filePath(QStringLiteral("Logs"));
    const auto folder = logs + QStringLiteral("/Twitch/Channels/fixture");
    ASSERT_TRUE(QDir().mkpath(cache));
    ASSERT_TRUE(QDir().mkpath(folder));

    const auto write = [](const QString &path) {
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_EQ(file.write("data"), 4);
        ASSERT_TRUE(file.flush());
        ASSERT_TRUE(file.setFileTime(
            QDateTime::fromString(QStringLiteral("2026-12-12T12:00:00Z"),
                                  Qt::ISODate),
            QFileDevice::FileModificationTime));
    };
    const auto cacheFile = cache + u'/' + QString(64, u'a');
    const auto personalFile = cache + QStringLiteral("/keep-me.txt");
    const auto expired = folder + QStringLiteral("/fixture-2026-12-12.log");
    const auto stream = folder + QStringLiteral("/fixture-1234567.log");
    write(cacheFile);
    write(personalFile);
    write(expired);
    write(stream);
    ASSERT_FALSE(::testing::Test::HasFatalFailure());

    const auto scan = storage::inspect(cache, logs);
    ASSERT_EQ(scan.cacheFiles.size(), 1);
    EXPECT_EQ(scan.cacheFiles.front().file.absoluteFilePath(), cacheFile);
    EXPECT_EQ(scan.chatLogsBytes, 8);
    ASSERT_EQ(scan.channels.size(), 1);
    const auto eligible =
        storage::olderDailyLogs(scan.channels.front(), 7, QDate(2026, 12, 30));
    ASSERT_EQ(eligible.size(), 1);
    EXPECT_EQ(eligible.front().file.absoluteFilePath(), expired);
    EXPECT_TRUE(
        storage::olderDailyLogs(scan.channels.front(), 0, QDate(2026, 12, 30))
            .empty());

    {
        QFile changed(expired);
        ASSERT_TRUE(changed.open(QIODevice::Append));
        ASSERT_EQ(changed.write("more"), 4);
    }
    EXPECT_EQ(storage::removeUnchanged(eligible).removed, 0);
    EXPECT_EQ(storage::removeUnchanged(scan.cacheFiles).removed, 1);
    EXPECT_TRUE(QFileInfo::exists(personalFile));
    EXPECT_TRUE(QFileInfo::exists(stream));
    EXPECT_TRUE(QFileInfo::exists(expired));
}

TEST(StorageReview, RetentionUsesProviderFoldersAndKeepsNewlySavedFiles)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto logs = profile.filePath(QStringLiteral("Logs"));
    const auto old = QDateTime::fromString(
        QStringLiteral("2026-12-12T12:00:00Z"), Qt::ISODate);
    for (const auto &provider : {"Twitch", "Youtube", "Tiktok"})
    {
        const auto folder = logs + QStringLiteral("/%1/Channels/fixture")
                                       .arg(QString::fromLatin1(provider));
        ASSERT_TRUE(QDir().mkpath(folder));
        QFile file(
            QDir(folder).filePath(QStringLiteral("fixture-2026-12-12.log")));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_EQ(file.write("first"), 5);
        ASSERT_TRUE(file.flush());
        ASSERT_TRUE(file.setFileTime(old, QFileDevice::FileModificationTime));
    }
    const auto scan = storage::inspect({}, logs);
    ASSERT_EQ(scan.channels.size(), 3);
    storage::ReviewedFiles entries;
    for (const auto &room : scan.channels)
    {
        EXPECT_TRUE(room.key.startsWith(QStringLiteral("Twitch/")) ||
                    room.key.startsWith(QStringLiteral("YouTube/")) ||
                    room.key.startsWith(QStringLiteral("TikTok/")));
        const auto expired =
            storage::olderDailyLogs(room, 7, QDate(2026, 12, 30));
        ASSERT_EQ(expired.size(), 1);
        entries.append(expired);
    }
    ASSERT_EQ(entries.size(), 3);

    // Normal atomic saves can put a new file under a previously reviewed name.
    const auto replaced = entries.back().file.absoluteFilePath();
    QSaveFile replacement(replaced);
    ASSERT_TRUE(replacement.open(QIODevice::WriteOnly));
    ASSERT_EQ(replacement.write("fresh"), 5);
    ASSERT_TRUE(replacement.commit());
    {
        QFile saved(replaced);
        ASSERT_TRUE(saved.open(QIODevice::ReadWrite));
        ASSERT_TRUE(saved.setFileTime(old, QFileDevice::FileModificationTime));
    }
    const auto cleaned = storage::removeUnchanged(entries);
    EXPECT_EQ(cleaned.removed, 2);
    EXPECT_TRUE(cleaned.retainedPaths.isEmpty());
    QFile kept(replaced);
    ASSERT_TRUE(kept.open(QIODevice::ReadOnly));
    EXPECT_EQ(kept.readAll(), "fresh");
}
