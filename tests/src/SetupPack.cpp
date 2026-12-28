// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/SetupPack.hpp"

#include "singletons/ThemeCustomization.hpp"
#include "Test.hpp"
#include "util/PowerCommands.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"

#include <QFile>
#include <QDir>
#include <QJsonDocument>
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

TEST(SetupPack, ForkChatPreviewKeepsPublicSplitsAcrossSavedWindows)
{
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    ASSERT_TRUE(QDir(folder.path()).mkdir(u"Settings"_s));
    const QJsonObject twitch{{"type"_L1, u"split"_s},
                             {"flexh"_L1, 2.0},
                             {"data"_L1,
                              QJsonObject{{"type"_L1, u"twitch"_s},
                                          {"name"_L1, u"fixture_room"_s},
                                          {"anonymous"_L1, true},
                                          {"credentials"_L1, u"FAKE_PRIVATE_ACCOUNT"_s}}},
                             {"filters"_L1, QJsonArray{u"foreign-filter"_s}},
                             {"moderationMode"_L1, true}};
    const QJsonObject kick{{"type"_L1, u"split"_s},
                           {"data"_L1,
                            QJsonObject{{"type"_L1, u"kick"_s},
                                        {"name"_L1, u"second_room"_s}}}};
    const QJsonObject whispers{{"type"_L1, u"split"_s},
                               {"data"_L1, QJsonObject{{"type"_L1, u"whispers"_s}}}};
    const QJsonObject first{{"title"_L1, u"Old channels"_s},
                            {"splits2"_L1,
                             QJsonObject{{"type"_L1, u"horizontal"_s},
                                         {"items"_L1, QJsonArray{twitch, whispers, kick}}}}};
    const QJsonObject second{{"selected"_L1, true}, {"splits2"_L1, kick}};
    const QJsonObject privateTab{{"splits2"_L1, whispers}};
    const QJsonObject popup{{"type"_L1, u"popup"_s}, {"tabs"_L1, QJsonArray{second}}};
    const QJsonObject main{{"type"_L1, u"main"_s},
                           {"tabs"_L1, QJsonArray{first, second, privateTab}}};
    const auto bytes =
        QJsonDocument(QJsonObject{{"windows"_L1, QJsonArray{popup, main}}}).toJson();
    QFile file(folder.filePath(u"Settings/window-layout.json"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_EQ(file.write(bytes), bytes.size());
    file.close();

    const auto preview = readForkChatTabs(folder.path());
    ASSERT_TRUE(preview) << preview.error().toStdString();
    EXPECT_EQ(preview->skippedTabs, 1);
    EXPECT_TRUE(preview->skippedPanes);
    ASSERT_EQ(preview->windows.size(), 2);
    EXPECT_EQ(preview->windows.front().label, u"Main window"_s);
    EXPECT_EQ(preview->windows.back().label, u"Saved window 1"_s);
    const auto &tabs = preview->windows.front().tabs;
    ASSERT_EQ(tabs.size(), 2);
    EXPECT_EQ(tabs.first().toObject().value("title"_L1).toString(), u"Old channels"_s);
    EXPECT_TRUE(tabs.last().toObject().value("selected"_L1).toBool());
    const auto splits = tabs.first().toObject().value("splits2"_L1).toObject();
    EXPECT_EQ(splits.value("type"_L1).toString(), u"horizontal"_s);
    const auto rooms = splits.value("items"_L1).toArray();
    ASSERT_EQ(rooms.size(), 2);
    EXPECT_EQ(rooms.first().toObject().value("flexh"_L1).toDouble(), 2.0);
    const auto source = rooms.first().toObject().value("data"_L1).toObject();
    EXPECT_EQ(source.value("name"_L1).toString(), u"fixture_room"_s);
    EXPECT_TRUE(source.value("anonymous"_L1).toBool());
    const auto selected = forkChatSelection(
        QJsonArray{tabs.first(), tabs.last(), preview->windows.back().tabs.first()});
    ASSERT_TRUE(selected);
    const auto openedTabs = selected->value("tabs"_L1).toArray();
    EXPECT_TRUE(openedTabs[1].toObject().value("selected"_L1).toBool());
    EXPECT_FALSE(openedTabs[2].toObject().value("selected"_L1).toBool());
    const auto sanitized = QJsonDocument(*selected).toJson();
    EXPECT_FALSE(sanitized.contains("FAKE_PRIVATE_ACCOUNT"));
    EXPECT_FALSE(sanitized.contains("foreign-filter"));
    EXPECT_FALSE(sanitized.contains("moderationMode"));
    EXPECT_FALSE(sanitized.contains("whispers"));

    const auto direct = readForkChatTabs(folder.filePath(u"Settings"_s));
    ASSERT_TRUE(direct);
    EXPECT_EQ(direct->windows.front().tabs, tabs);
    const auto filePreview = readForkChatTabs(u"\"%1\""_s.arg(file.fileName()));
    ASSERT_TRUE(filePreview);
    EXPECT_EQ(filePreview->windows.back().tabs, preview->windows.back().tabs);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll(), bytes);
}

TEST(SetupPack, ForkChatPreviewReportsMissingOrUnsupportedLayouts)
{
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    EXPECT_FALSE(readForkChatTabs(folder.path()));
    EXPECT_FALSE(readForkChatTabs(u"\""_s));

    QFile layout(folder.filePath(u"window-layout.json"_s));
    ASSERT_TRUE(layout.open(QIODevice::WriteOnly));
    ASSERT_GT(layout.write("invalid JSON"), 0);
    layout.close();
    EXPECT_FALSE(readForkChatTabs(folder.path()));

    ASSERT_TRUE(layout.open(QIODevice::WriteOnly | QIODevice::Truncate));
    ASSERT_GT(layout.write(R"({"windows":[{"type":"main","tabs":[{
        "splits2":{"type":"split","data":{"type":"whispers","name":"private"}}
    }]}]})"), 0);
    layout.close();
    EXPECT_FALSE(readForkChatTabs(folder.path()));
}

TEST(SetupPack, ForkChatPreviewLetsLargeLayoutsOpenInBatches)
{
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    const auto tab =
        setupScene().value("tabs"_L1).toArray().first().toObject();
    QJsonArray tabs;
    for (int i = 0; i < 65; ++i)
    {
        tabs.append(tab);
    }
    const auto bytes = QJsonDocument(QJsonObject{{"tabs"_L1, tabs}}).toJson();
    QFile file(folder.filePath(u"saved-window.json"_s));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_EQ(file.write(bytes), bytes.size());
    file.close();

    const auto preview = readForkChatTabs(file.fileName());
    ASSERT_TRUE(preview);
    ASSERT_EQ(preview->windows.size(), 1);
    EXPECT_EQ(preview->windows.front().tabs.size(), 65);
    EXPECT_FALSE(forkChatSelection(preview->windows.front().tabs));
    const auto selection =
        forkChatSelection(QJsonArray{preview->windows.front().tabs.last()});
    ASSERT_TRUE(selection);
    EXPECT_TRUE(selection->value("tabs"_L1).toArray().first().toObject()
                    .value("selected"_L1).toBool());
}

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
