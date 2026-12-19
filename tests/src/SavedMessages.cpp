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

TEST(SavedMessages, PrivateFeaturesArePerChatAndPersistAcrossLoads)
{
    QTemporaryDir profile;
    QTemporaryDir otherProfile;
    ASSERT_TRUE(profile.isValid());
    ASSERT_TRUE(otherProfile.isValid());
    const auto chat = QStringLiteral("Twitch:preview_channel");
    const auto combined = QStringLiteral("Multi:preview_and_another");
    ASSERT_TRUE(featureChatMessage(profile.path(), chat, sampleMessage()));
    auto first = featuredChatMessage(profile.path(), chat);
    ASSERT_TRUE(first);
    EXPECT_FALSE(featuredChatMessage(profile.path(), combined));
    EXPECT_FALSE(featuredChatMessage(otherProfile.path(), chat));
    EXPECT_EQ(featuredChatMessage(profile.path(), chat)->key, first->key);

    auto replacement = sampleMessage();
    replacement.messageId = QStringLiteral("replacement-id");
    replacement.text = QStringLiteral("A different local feature.");
    ASSERT_TRUE(featureChatMessage(profile.path(), chat, replacement));
    ASSERT_TRUE(featureChatMessage(profile.path(), combined, sampleMessage()));
    EXPECT_FALSE(unfeatureChatMessage(profile.path(), chat, first->key));
    auto current = featuredChatMessage(profile.path(), chat);
    ASSERT_TRUE(current);
    EXPECT_EQ(current->text, replacement.text);
    ASSERT_TRUE(unfeatureChatMessage(profile.path(), chat, current->key));
    EXPECT_FALSE(featuredChatMessage(profile.path(), chat));
    EXPECT_TRUE(featuredChatMessage(profile.path(), combined));

    const auto saved = loadSavedMessages(profile.path());
    ASSERT_TRUE(saved);
    EXPECT_TRUE(saved->empty());
}
