// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/AppImageLauncher.hpp"

#include "Test.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

using namespace chatterino;

namespace {

constexpr auto ENTRY = "applications/app.muggyrino.chat.AppImage.desktop";
constexpr auto ICON =
    "icons/hicolor/256x256/apps/app.muggyrino.chat.AppImage.png";

void writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    ASSERT_EQ(file.write(contents), contents.size());
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

void createImage(const QString &path)
{
    writeFile(path, QByteArray("\x7f"
                               "ELF\x02\x01\x01\x00"
                               "AI\x02",
                               11));
    ASSERT_TRUE(QFile::setPermissions(path, QFileDevice::ReadOwner |
                                                QFileDevice::WriteOwner |
                                                QFileDevice::ExeOwner));
}

}  // namespace

TEST(AppImageLauncher, AddsALauncherAndEscapesTheFilename)
{
    QTemporaryDir root;
    ASSERT_TRUE(root.isValid());
    const auto image =
        root.filePath(QStringLiteral("MuggyRino 100%f $build=1.AppImage"));
    const auto data = root.filePath(QStringLiteral("data"));
    createImage(image);

    EXPECT_EQ(appimage::addLauncher(image, data, "installer icon"),
              appimage::LauncherResult::Added);
    const auto launcher = readFile(QDir(data).filePath(ENTRY));
    EXPECT_TRUE(launcher.contains("Exec=/bin/sh -c "));
    EXPECT_TRUE(
        launcher.contains("MuggyRino 100%%f \\\\$build=1.AppImage\"\n"));
    EXPECT_TRUE(launcher.contains("Icon=app.muggyrino.chat.AppImage\n"));
    EXPECT_EQ(readFile(QDir(data).filePath(ICON)), "installer icon");
    EXPECT_EQ(appimage::addLauncher(image, data, "new artwork"),
              appimage::LauncherResult::AlreadyAdded);
    EXPECT_EQ(readFile(QDir(data).filePath(ICON)), "installer icon");
}

TEST(AppImageLauncher, KeepsTheExistingLauncherAndProfile)
{
    QTemporaryDir root;
    ASSERT_TRUE(root.isValid());
    const auto first = root.filePath(QStringLiteral("Original.AppImage"));
    const auto later = root.filePath(QStringLiteral("New.AppImage"));
    createImage(first);
    createImage(later);
    EXPECT_EQ(appimage::addLauncher(first, root.path(), "original icon"),
              appimage::LauncherResult::Added);
    const auto desktop = root.filePath(ENTRY);
    const auto settings = root.filePath(QStringLiteral("settings.json"));
    const auto originalEntry = readFile(desktop);
    writeFile(settings, "existing profile");

    EXPECT_EQ(appimage::addLauncher(later, root.path(), "new icon"),
              appimage::LauncherResult::Conflict);
    EXPECT_EQ(readFile(desktop), originalEntry);
    EXPECT_EQ(readFile(settings), "existing profile");
    EXPECT_EQ(readFile(root.filePath(ICON)), "original icon");
}

TEST(AppImageLauncher, RejectsAnInvalidImageWithoutCreatingALauncher)
{
    QTemporaryDir root;
    ASSERT_TRUE(root.isValid());
    const auto invalid = root.filePath(QStringLiteral("Invalid.AppImage"));
    writeFile(invalid, "not an AppImage");
    EXPECT_EQ(appimage::addLauncher(invalid, root.path(), "unused"),
              appimage::LauncherResult::Failed);
    EXPECT_FALSE(
        QFileInfo::exists(root.filePath(QStringLiteral("applications"))));
}

TEST(AppImageLauncher, RepairsOnlyAnUnchangedShortcutToAMovedAppImage)
{
    using namespace chatterino::appimage;
    QTemporaryDir root;
    ASSERT_TRUE(root.isValid());
    const auto original = root.filePath(QStringLiteral("Previous.AppImage"));
    const auto moved = root.filePath(QStringLiteral("New folder 100%.AppImage"));
    createImage(original);
    ASSERT_EQ(addLauncher(original, root.path(), "icon"), LauncherResult::Added);
    ASSERT_TRUE(QFile::rename(original, moved));
    ASSERT_EQ(launcherStatus(moved, root.path()), LauncherStatus::Moved);

    const auto shortcut = root.filePath(ENTRY);
    const auto originalContents = readFile(shortcut);
    const auto edited = originalContents + "# custom menu edit\n";
    writeFile(shortcut, edited);
    EXPECT_EQ(launcherStatus(moved, root.path()), LauncherStatus::AnotherLauncher);
    EXPECT_EQ(repairLauncher(moved, root.path()), LauncherResult::Conflict);
    EXPECT_EQ(readFile(shortcut), edited);

    writeFile(shortcut, originalContents);
    EXPECT_EQ(repairLauncher(moved, root.path()), LauncherResult::Added);
    EXPECT_EQ(launcherStatus(moved, root.path()), LauncherStatus::Current);
    EXPECT_EQ(readFile(root.filePath(ICON)), "icon");
}
