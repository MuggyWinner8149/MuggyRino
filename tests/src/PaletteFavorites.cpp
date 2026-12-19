// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/PaletteFavorites.hpp"

#include "Test.hpp"

#include <QFile>
#include <QTemporaryDir>

using namespace chatterino;

TEST(PaletteFavorites, PreservesPinOrderAndIsolatesProfiles)
{
    QTemporaryDir first;
    QTemporaryDir second;
    ASSERT_TRUE(first.isValid());
    ASSERT_TRUE(second.isValid());
    const auto builtin = QStringLiteral("builtin:quick-switcher");
    const auto command =
        QStringLiteral("command:2aeb107d-c0e5-4ca2-afca-68aa56335c3d");

    ASSERT_TRUE(setPaletteFavorite(first.path(), command, true));
    ASSERT_TRUE(setPaletteFavorite(first.path(), builtin, true));
    ASSERT_TRUE(setPaletteFavorite(first.path(), command, true));
    const auto favorites = loadPaletteFavorites(first.path());
    const auto other = loadPaletteFavorites(second.path());
    ASSERT_TRUE(favorites);
    ASSERT_TRUE(other);
    EXPECT_EQ(*favorites, (QStringList{command, builtin}));
    EXPECT_TRUE(other->isEmpty());

    ASSERT_TRUE(movePaletteFavorite(first.path(), builtin, -1));
    const auto reordered = loadPaletteFavorites(first.path());
    ASSERT_TRUE(reordered);
    EXPECT_EQ(*reordered, (QStringList{builtin, command}));

    ASSERT_TRUE(setPaletteFavorite(first.path(), command, false));
    const auto remaining = loadPaletteFavorites(first.path());
    ASSERT_TRUE(remaining);
    EXPECT_EQ(*remaining, QStringList{builtin});
}

TEST(PaletteFavorites, KeepsInvalidStoreAndRejectsInvalidId)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    QFile file(profile.filePath(QStringLiteral("palette-favorites.json")));
    EXPECT_FALSE(
        setPaletteFavorite(profile.path(), QStringLiteral("label"), true));
    EXPECT_FALSE(file.exists());

    const QByteArray original =
        R"({"version":1,"pins":["builtin:one","builtin:one"]})";
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_EQ(file.write(original), original.size());
    file.close();

    EXPECT_FALSE(loadPaletteFavorites(profile.path()));
    EXPECT_FALSE(setPaletteFavorite(profile.path(),
                                    QStringLiteral("builtin:two"), true));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll(), original);
}
