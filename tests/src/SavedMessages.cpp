// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/SavedMessages.hpp"

#include "Test.hpp"

#include <QFile>
#include <QTemporaryDir>

using namespace chatterino;

namespace {

SavedMessage sampleMessage()
{
    return {
        .messageId = QStringLiteral("sample-chat-id"),
        .platform = QStringLiteral("Twitch"),
        .channel = QStringLiteral("preview_channel"),
        .author = QStringLiteral("sample_author"),
        .text = QStringLiteral("Remember this game setting."),
        .sentAt = QDateTime::fromString(QStringLiteral("2026-12-10T10:00:00Z"),
                                        Qt::ISODate),
    };
}

}  // namespace

TEST(SavedMessages, SavesEditsDeduplicatesAndRemovesAcrossLoads)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto first = saveChatMessage(profile.path(), sampleMessage());
    ASSERT_TRUE(first);
    ASSERT_FALSE(first->key.isEmpty());
    ASSERT_TRUE(setSavedMessageNote(profile.path(), first->key,
                                    QStringLiteral("Try after the stream.")));

    const auto repeat = saveChatMessage(profile.path(), sampleMessage());
    ASSERT_TRUE(repeat);
    EXPECT_EQ(repeat->key, first->key);
    const auto messages = loadSavedMessages(profile.path());
    ASSERT_TRUE(messages);
    ASSERT_EQ(messages->size(), 1U);
    EXPECT_EQ(messages->front().note, QStringLiteral("Try after the stream."));
    EXPECT_EQ(messages->front().text, sampleMessage().text);
    EXPECT_EQ(messages->front().sentAt, sampleMessage().sentAt);

    ASSERT_TRUE(removeSavedMessage(profile.path(), first->key));
    const auto emptied = loadSavedMessages(profile.path());
    ASSERT_TRUE(emptied);
    EXPECT_TRUE(emptied->empty());
}

TEST(SavedMessages, AFailedReadDoesNotReplaceTheStoredFile)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    QFile file(profile.filePath(QStringLiteral("saved-messages.json")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    const QByteArray unparseable("{ incomplete");
    ASSERT_EQ(file.write(unparseable), unparseable.size());
    file.close();

    EXPECT_FALSE(loadSavedMessages(profile.path()));
    EXPECT_FALSE(saveChatMessage(profile.path(), sampleMessage()));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll(), unparseable);
}
