// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/SetupPack.hpp"

#include "singletons/ThemeCustomization.hpp"
#include "Test.hpp"
#include "util/PowerCommands.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"

#include <QFile>
#include <QTemporaryDir>

using namespace chatterino;
using namespace Qt::StringLiterals;

namespace {

constexpr auto PATH_SENTINEL = "/tmp/private-test/SAMPLE_ASSET";

QJsonObject setupScene()
{
    const QJsonObject group{
        {"id"_L1, u"test-group"_s},
        {"name"_L1, u"Test group"_s},
        {"icon"_L1, u"custom"_s},
        {"customIconPath"_L1, QString::fromUtf8(PATH_SENTINEL)}};
    const QJsonObject source{{"type"_L1, u"twitch"_s},
                             {"name"_L1, u"sample_channel"_s},
                             {"anonymous"_L1, true},
                             {"credentials"_L1, u"FAKE_PRIVATE_ACCOUNT"_s}};
    const QJsonObject node{
        {"type"_L1, u"split"_s},
        {"data"_L1, source},
        {"filters"_L1, QJsonArray{u"2aeb107d-c0e5-4ca2-afca-68aa56335c3d"_s}},
        {"sceneAppearance"_L1, QJsonObject{{"textSize"_L1, 130}}}};
    const QJsonObject tab{{"groupId"_L1, u"test-group"_s},
                          {"title"_L1, u"Test tab"_s},
                          {"splits2"_L1, node}};
    return {{"tabs"_L1, QJsonArray{tab}}, {"groups"_L1, QJsonArray{group}}};
}

}  // namespace

TEST(SetupPack, RoundtripKeepsPortableDataAndNeverOverwrites)
{
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    const auto path = folder.filePath(u"preview.muggysetup"_s);
    ThemeCustomizationProfile theme;
    theme.name = u"Night palette"_s;
    theme.wallpaperSource = QString::fromUtf8(PATH_SENTINEL);
    auto themeJson = buildCustomizedTheme(theme);
    themeJson.insert("credentials"_L1, u"FAKE_PRIVATE_ACCOUNT"_s);
    const auto command = encodePowerCommand({
        .id = u"2aeb107d-c0e5-4ca2-afca-68aa56335c3d"_s,
        .name = u"Copy notes"_s,
        .steps = {PowerCommandStep::CopyFormatted},
        .copyTemplate = u"[{channel}] {message}"_s,
    });
    const std::vector<SetupPackItem> source{
        {SetupPackKind::Scene, u"Evening"_s, setupScene()},
        {SetupPackKind::Theme, theme.name, themeJson},
        {SetupPackKind::Command, u"Copy notes"_s, command}};
    ASSERT_TRUE(writeSetupPack(path, source));

    QFile packedFile(path);
    ASSERT_TRUE(packedFile.open(QIODevice::ReadOnly));
    const auto packedBytes = packedFile.readAll();
    packedFile.close();
    EXPECT_FALSE(packedBytes.contains(PATH_SENTINEL));
    EXPECT_FALSE(packedBytes.contains("FAKE_PRIVATE_ACCOUNT"));
    EXPECT_FALSE(packedBytes.contains("\"filters\""));
    EXPECT_FALSE(packedBytes.contains("customIconPath"));
    EXPECT_FALSE(writeSetupPack(path, source));
    ASSERT_TRUE(packedFile.open(QIODevice::ReadOnly));
    EXPECT_EQ(packedFile.readAll(), packedBytes);

    const auto result = readSetupPack(path);
    ASSERT_TRUE(result);
    ASSERT_EQ(result->items.size(), 3U);
    const auto tab =
        result->items[0].payload.value("tabs"_L1).toArray().first().toObject();
    const auto node = tab.value("splits2"_L1).toObject();
    EXPECT_TRUE(
        node.value("data"_L1).toObject().value("anonymous"_L1).toBool());
    EXPECT_EQ(node.value("sceneAppearance"_L1)
                  .toObject()
                  .value("textSize"_L1)
                  .toInt(),
              130);
    EXPECT_TRUE(
        setupPackItemSummary(result->items[0]).contains(u"filter assignments"));
    EXPECT_TRUE(
        setupPackItemSummary(result->items[1]).contains(u"Wallpaper media"));
    EXPECT_TRUE(setupPackItemSummary(result->items[2])
                    .contains(u"[{channel}] {message}"));
    EXPECT_TRUE(addWorkspaceScene(folder.path(), result->items[0].name,
                                  result->items[0].payload));
    EXPECT_FALSE(addWorkspaceScene(folder.path(), result->items[0].name,
                                   result->items[0].payload));
    const auto storedScenes = loadWorkspaceScenes(folder.path());
    ASSERT_TRUE(storedScenes);
    EXPECT_EQ(storedScenes->size(), 1);
}

TEST(SetupPack, PreviewRenamesConflictsAndHonorsCapacity)
{
    SetupPackCatalog profile;
    profile.names[0] = {u"Evening"_s, u"Evening (imported)"_s};
    profile.unavailable[1] = true;
    for (int index = 0; index < MAX_POWER_COMMANDS; ++index)
    {
        profile.names[2].append(QString::number(index));
    }
    const std::vector<SetupPackItem> items{
        {SetupPackKind::Scene, u"evening"_s, {}},
        {SetupPackKind::Scene, u"evening"_s, {}},
        {SetupPackKind::Theme, u"Night palette"_s, {}},
        {SetupPackKind::Command, u"Copy notes"_s, {}}};
    const auto plan = planSetupPackImport(profile, items);
    ASSERT_EQ(plan.size(), 4U);
    EXPECT_EQ(plan[0].name, u"evening (imported 2)"_s);
    EXPECT_EQ(plan[1].name, u"evening (imported 3)"_s);
    EXPECT_FALSE(plan[2].unavailableReason.isEmpty());
    EXPECT_FALSE(plan[3].unavailableReason.isEmpty());
}
