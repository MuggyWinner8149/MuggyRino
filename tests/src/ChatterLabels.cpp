// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/ChatterLabels.hpp"

#include "Test.hpp"

#include <QFile>
#include <QTemporaryDir>

using namespace chatterino;

TEST(ChatterLabels, LinksOnlyExplicitAccounts)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    ASSERT_TRUE(setChatterLabel(profile.path(), {"Twitch", "@Example", "Helpful builds"}));
    ASSERT_TRUE(setChatterLabel(profile.path(), {"YouTube", "UCAbCd", "Helpful builds"}));
    const auto labels = loadChatterLabels(profile.path());
    ASSERT_TRUE(labels);
    ASSERT_EQ(labels->size(), 2);
    EXPECT_EQ(chatterLabelFor(*labels, "Twitch", "example"), "Helpful builds");
    EXPECT_EQ(chatterLabelFor(*labels, "YouTube", "UCAbCd"), "Helpful builds");
    EXPECT_TRUE(chatterLabelFor(*labels, "YouTube", "UCABCD").isEmpty());
    EXPECT_TRUE(chatterLabelFor(*labels, "Kick", "example").isEmpty());

    ASSERT_TRUE(setChatterLabel(profile.path(), {"Twitch", "example", {}}));
    const auto after = loadChatterLabels(profile.path());
    ASSERT_TRUE(after);
    EXPECT_TRUE(chatterLabelFor(*after, "Twitch", "example").isEmpty());
    EXPECT_EQ(chatterLabelFor(*after, "YouTube", "UCAbCd"), "Helpful builds");
}

TEST(ChatterLabels, KeepsMalformedFilesIntact)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    QFile file(profile.filePath("chatter-labels.json"));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_EQ(file.write("not a label file"), 16);
    file.close();
    EXPECT_FALSE(setChatterLabel(profile.path(), {"Twitch", "example", "Helpful builds"}));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll(), "not a label file");
}
