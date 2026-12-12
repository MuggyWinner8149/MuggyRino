// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/SavedChatDrafts.hpp"

#include "Test.hpp"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

using namespace chatterino;
using namespace Qt::Literals::StringLiterals;

namespace {

const auto FIRST_ROOM = u"2\naccount-one\nfixture-room"_s;
const auto OTHER_ACCOUNT = u"2\naccount-two\nfixture-room"_s;
const auto OTHER_ROOM = u"2\naccount-one\nfixture-room-two"_s;
const auto OTHER_PROVIDER = u"10\naccount-one\nfixture-room"_s;

}  // namespace

TEST(SavedChatDrafts, StoresTextForEachRoomAndAccount)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto folder = profile.path();
    const auto first = u"  A draft that keeps its spacing. 🎵  "_s;
    const auto other = u"Something for the other account."_s;

    ASSERT_EQ(loadSavedChatDraft(folder, FIRST_ROOM), QString{});
    ASSERT_TRUE(replaceSavedChatDraft(folder, FIRST_ROOM, {}, first));
    ASSERT_TRUE(replaceSavedChatDraft(folder, OTHER_ACCOUNT, {}, other));
    EXPECT_EQ(loadSavedChatDraft(folder, FIRST_ROOM), first);
    EXPECT_EQ(loadSavedChatDraft(folder, OTHER_ACCOUNT), other);
    EXPECT_EQ(loadSavedChatDraft(folder, OTHER_ROOM), QString{});
    EXPECT_EQ(loadSavedChatDraft(folder, OTHER_PROVIDER), QString{});

    QFile file(profile.filePath(u"saved-chat-drafts.json"_s));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const auto contents = file.readAll();
    EXPECT_FALSE(contents.contains("account-one"));
    EXPECT_FALSE(contents.contains("fixture-room"));
#ifdef Q_OS_UNIX
    const auto others = QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                        QFileDevice::ReadOther | QFileDevice::WriteOther;
    EXPECT_EQ(QFileInfo(file).permissions() & others,
              QFileDevice::Permissions{});
#endif
    file.close();

    ASSERT_TRUE(replaceSavedChatDraft(folder, FIRST_ROOM, first, {}));
    EXPECT_EQ(loadSavedChatDraft(folder, FIRST_ROOM), QString{});
    EXPECT_EQ(loadSavedChatDraft(folder, OTHER_ACCOUNT), other);
}

TEST(SavedChatDrafts, StaleMenusCannotReplaceOrRemoveANewerDraft)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto folder = profile.path();
    const auto initial = u"First draft"_s;
    const auto newer = u"Newer draft"_s;

    ASSERT_TRUE(replaceSavedChatDraft(folder, FIRST_ROOM, {}, initial));
    ASSERT_TRUE(replaceSavedChatDraft(folder, FIRST_ROOM, initial, newer));
    EXPECT_FALSE(replaceSavedChatDraft(folder, FIRST_ROOM, initial, {}));
    EXPECT_FALSE(replaceSavedChatDraft(folder, FIRST_ROOM, initial, u"Stale"));
    EXPECT_EQ(loadSavedChatDraft(folder, FIRST_ROOM), newer);
}

TEST(SavedChatDrafts, InvalidFileIsNotReplacedAndMissingProfileIsRejected)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto missing = profile.filePath(u"missing"_s);
    EXPECT_FALSE(loadSavedChatDraft(missing, FIRST_ROOM));
    EXPECT_FALSE(replaceSavedChatDraft(missing, FIRST_ROOM, {}, u"Draft"));

    QFile file(profile.filePath(u"saved-chat-drafts.json"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    const QByteArray invalid("{ draft file interrupted");
    ASSERT_EQ(file.write(invalid), invalid.size());
    file.close();

    EXPECT_FALSE(loadSavedChatDraft(profile.path(), FIRST_ROOM));
    EXPECT_FALSE(
        replaceSavedChatDraft(profile.path(), FIRST_ROOM, {}, u"Draft"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll(), invalid);
}

TEST(SavedChatDrafts, RejectsCommandsWhispersAndOversizeText)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto folder = profile.path();
    EXPECT_TRUE(isSavableChatDraft(u".wave to everyone"));
    EXPECT_FALSE(isSavableChatDraft(u"    "));
    EXPECT_FALSE(
        replaceSavedChatDraft(folder, FIRST_ROOM, {}, u"  /w someone secret"));
    EXPECT_FALSE(
        replaceSavedChatDraft(folder, FIRST_ROOM, {}, u".W someone secret"));
    EXPECT_FALSE(replaceSavedChatDraft(folder, FIRST_ROOM, {}, u"/clear"));
    EXPECT_FALSE(replaceSavedChatDraft(
        folder, FIRST_ROOM, {}, QString(SAVED_CHAT_DRAFT_LIMIT + 1, u'x')));
    EXPECT_FALSE(QFile::exists(profile.filePath(u"saved-chat-drafts.json"_s)));
}
