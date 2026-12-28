// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/SetupPack.hpp"

#include "common/ChatAppearance.hpp"
#include "providers/youtube/YouTubeApi.hpp"
#include "singletons/Theme.hpp"
#include "singletons/ThemeCustomization.hpp"
#include "util/PowerCommands.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

constexpr qsizetype MAX_PACK_BYTES = 8 * 1024 * 1024;
constexpr int MAX_PACK_ITEMS = 100;
constexpr int MAX_THEME_BYTES = 256 * 1024;
constexpr int MAX_DEPTH = 24;
constexpr int MAX_SCENE_NODES = 256;
constexpr qsizetype MAX_IMPORT_TABS = 512;
constexpr int OMIT_WALLPAPER = 1;
constexpr int OMIT_FILTERS = 2;
constexpr int OMIT_ICONS = 4;

std::optional<SetupPackKind> decodeKind(QStringView value)
{
    if (value == u"scene")
        return SetupPackKind::Scene;
    if (value == u"theme")
        return SetupPackKind::Theme;
    if (value == u"command")
        return SetupPackKind::Command;
    return {};
}

QString encodeKind(SetupPackKind kind)
{
    switch (kind)
    {
        case SetupPackKind::Scene:
            return u"scene"_s;
        case SetupPackKind::Theme:
            return u"theme"_s;
        case SetupPackKind::Command:
            return u"command"_s;
    }
    return {};
}

QString safeDisplayText(const QString &text, qsizetype length)
{
    QString result;
    for (const auto &ch : text.left(length))
    {
        if (ch.category() != QChar::Other_Control &&
            ch.category() != QChar::Other_Format)
        {
            result.append(ch);
        }
    }
    return result.trimmed();
}

qsizetype nameLimit(SetupPackKind kind)
{
    return kind == SetupPackKind::Scene ? 64 : 80;
}

void copyBooleans(QJsonObject &target, const QJsonObject &source,
                  std::initializer_list<QLatin1StringView> keys)
{
    for (const auto key : keys)
    {
        const auto value = source.value(key);
        if (value.isBool())
            target.insert(key, value);
    }
}

void copyColor(QJsonObject &target, const QJsonObject &source,
               QLatin1StringView key)
{
    const QColor color(source.value(key).toString());
    if (color.isValid())
        target.insert(key, color.name(QColor::HexArgb));
}

QString publicChannel(QStringView platform, QString name)
{
    if (name.size() > 115 || name != name.trimmed())
        return {};
    if (platform == u"youtube")
    {
        static const QRegularExpression stable(
            u"\\A(?:video:[A-Za-z0-9_-]{11}|channel:UC[A-Za-z0-9_-]{22}|handle:@?[\\p{L}\\p{M}\\p{N}._·-]{1,80})\\z"_s);
        return stable.match(name).hasMatch() && YouTubeApi::isValidSource(name)
                   ? YouTubeApi::normalizeSource(name)
                   : QString{};
    }
    if (platform == u"tiktok" && name.startsWith(u'@'))
        name.remove(0, 1);
    if (platform != u"twitch" && platform != u"kick" && platform != u"tiktok")
        return {};
    static const QRegularExpression simple(u"\\A[A-Za-z0-9_.-]{1,64}\\z"_s);
    return simple.match(name).hasMatch() && name != u"." && name != u".."
               ? name
               : QString{};
}

std::optional<QJsonObject> portableSource(const QJsonObject &source)
{
    const auto type = source.value("type"_L1).toString().toLower();
    QJsonObject result{{"type"_L1, type}};
    if (type == u"none")
        return result;
    if (type == u"multi")
    {
        const auto children = source.value("children"_L1).toArray();
        if (children.isEmpty() || children.size() > 32)
            return {};
        QJsonArray portable;
        for (const auto &value : children)
        {
            const auto child = value.toObject();
            const auto platform =
                child.value("platform"_L1).toString().toLower();
            const auto channel =
                publicChannel(platform, child.value("channel"_L1).toString());
            if (channel.isEmpty())
                return {};
            QJsonObject record{{"platform"_L1, platform},
                               {"channel"_L1, channel}};
            if (platform == u"twitch")
                copyBooleans(record, child, {"anonymous"_L1});
            portable.append(record);
        }
        result.insert("children"_L1, portable);
        const auto mode = source.value("indicatorMode"_L1).toString();
        static const QRegularExpression safeMode(u"\\A[A-Za-z_]{1,64}\\z"_s);
        if (safeMode.match(mode).hasMatch())
            result.insert("indicatorMode"_L1, mode);
        result.insert("activeIndex"_L1,
                      std::clamp(source.value("activeIndex"_L1).toInt(), 0,
                                 static_cast<int>(children.size()) - 1));
        return result;
    }
    const auto channel =
        publicChannel(type, source.value("name"_L1).toString());
    if (channel.isEmpty())
        return {};
    result.insert("name"_L1, channel);
    if (type == u"twitch")
        copyBooleans(result, source, {"anonymous"_L1});
    return result;
}

std::optional<QJsonObject> portableNode(const QJsonObject &node, int depth,
                                        int &nodeCount, int &omitted)
{
    if (depth > MAX_DEPTH || ++nodeCount > MAX_SCENE_NODES)
        return {};
    const auto type = node.value("type"_L1).toString();
    QJsonObject result;
    for (const auto key : {"flexh"_L1, "flexv"_L1})
    {
        const auto flex = node.value(key);
        if (flex.isDouble())
            result.insert(key, std::clamp(flex.toDouble(), 0.01, 1000.0));
    }
    if (type.isEmpty() && depth == 0 && !node.contains("data"_L1) &&
        !node.contains("items"_L1))
    {
        return result;
    }
    result.insert("type"_L1, type);
    if (type == u"split")
    {
        const auto source = portableSource(node.value("data"_L1).toObject());
        if (!source)
            return {};
        result.insert("data"_L1, *source);
        copyBooleans(
            result, node,
            {"moderationMode"_L1, "checkSpelling"_L1, "readingView"_L1});
        omitted |=
            node.value("filters"_L1).toArray().isEmpty() ? 0 : OMIT_FILTERS;
        const auto appearance = node.value("sceneAppearance"_L1).toObject();
        const auto normalized =
            ChatAppearance{
                .textSize = appearance.value("textSize"_L1).toInt(),
                .lineSpacing = appearance.value("lineSpacing"_L1).toInt(),
                .badgeSize = appearance.value("badgeSize"_L1).toInt(),
                .stillEmotes = appearance.value("stillEmotes"_L1).toInt(),
                .backgroundDimming =
                    appearance.value("backgroundDimming"_L1).toInt(),
                .iconSize = appearance.value("iconSize"_L1).toInt(),
                .timestampSize = appearance.value("timestampSize"_L1).toInt(),
            }
                .normalized();
        if (normalized != ChatAppearance{})
        {
            result.insert(
                "sceneAppearance"_L1,
                QJsonObject{
                    {"textSize"_L1, normalized.textSize},
                    {"lineSpacing"_L1, normalized.lineSpacing},
                    {"badgeSize"_L1, normalized.badgeSize},
                    {"stillEmotes"_L1, normalized.stillEmotes},
                    {"backgroundDimming"_L1, normalized.backgroundDimming},
                    {"iconSize"_L1, normalized.iconSize},
                    {"timestampSize"_L1, normalized.timestampSize}});
        }
        return result;
    }
    if (type != u"vertical" && type != u"horizontal")
        return {};
    const auto children = node.value("items"_L1).toArray();
    if (children.isEmpty() || children.size() > 128)
        return {};
    QJsonArray portable;
    for (const auto &value : children)
    {
        if (!value.isObject())
            return {};
        const auto child =
            portableNode(value.toObject(), depth + 1, nodeCount, omitted);
        if (!child)
            return {};
        portable.append(*child);
    }
    result.insert("items"_L1, portable);
    return result;
}

std::optional<QJsonObject> portableScene(const QJsonObject &layout,
                                         int &omitted)
{
    const auto tabs = layout.value("tabs"_L1).toArray();
    const auto groups = layout.value("groups"_L1).toArray();
    if (tabs.isEmpty() || tabs.size() > 64 || groups.size() > 64 ||
        !validateWorkspaceSceneLayout(layout))
        return {};

    QJsonArray portableGroups;
    for (const auto &value : groups)
    {
        const auto group = value.toObject();
        const auto id = group.value("id"_L1).toString();
        static const QRegularExpression safeId(
            u"\\A[A-Za-z0-9_{}-]{1,64}\\z"_s);
        if (!safeId.match(id).hasMatch())
            return {};
        QJsonObject result{
            {"id"_L1, id},
            {"name"_L1,
             safeDisplayText(group.value("name"_L1).toString(), 160)}};
        const auto mode = group.value("colorMode"_L1).toString();
        if (mode == u"theme" || mode == u"none" || mode == u"custom")
            result.insert("colorMode"_L1, mode);
        copyColor(result, group, "color"_L1);
        copyBooleans(result, group,
                     {"collapsed"_L1, "muted"_L1, "openMenuOnClick"_L1});
        const auto icon = group.value("icon"_L1).toString();
        if (icon == u"custom" || group.contains("customIcon"_L1) ||
            group.contains("customIconPath"_L1))
        {
            omitted |= OMIT_ICONS;
            result.insert("icon"_L1, u"folder"_s);
        }
        else
        {
            static const QRegularExpression builtInIcon(
                u"\\A[A-Za-z_-]{1,32}\\z"_s);
            if (builtInIcon.match(icon).hasMatch())
                result.insert("icon"_L1, icon);
        }
        portableGroups.append(result);
    }
    QJsonArray portableTabs;
    int nodeCount = 0;
    for (const auto &value : tabs)
    {
        const auto tab = value.toObject();
        const auto node = portableNode(tab.value("splits2"_L1).toObject(), 0,
                                       nodeCount, omitted);
        if (!node)
            return {};
        QJsonObject result{{"splits2"_L1, *node}};
        copyBooleans(
            result, tab,
            {"selected"_L1, "highlightsEnabled"_L1, "alwaysVisible"_L1});
        for (const auto key : {"title"_L1, "previewTitle"_L1})
        {
            const auto text = safeDisplayText(tab.value(key).toString(), 200);
            if (!text.isEmpty())
                result.insert(key, text);
        }
        copyColor(result, tab, "tabColor"_L1);
        const auto group = tab.value("groupId"_L1).toString();
        if (!group.isEmpty())
            result.insert("groupId"_L1, group);
        const int index = tab.value("ungroupedIndex"_L1).toInt(-1);
        if (index >= 0 && index < 64)
            result.insert("ungroupedIndex"_L1, index);
        portableTabs.append(result);
    }
    QJsonObject sanitized{{"tabs"_L1, portableTabs},
                          {"groups"_L1, portableGroups}};
    return validateWorkspaceSceneLayout(sanitized) ? std::optional{sanitized}
                                                   : std::nullopt;
}

std::optional<QJsonObject> importedChatNode(const QJsonObject &node, int depth,
                                           int &nodes, bool &skippedPanes)
{
    if (depth > MAX_DEPTH)
    {
        skippedPanes = true;
        return {};
    }
    if (++nodes > MAX_SCENE_NODES)
    {
        return {};
    }
    const auto type = node.value("type"_L1).toString();
    QJsonObject result{{"type"_L1, type}};
    for (const auto key : {"flexh"_L1, "flexv"_L1})
    {
        const auto flex = node.value(key);
        if (flex.isDouble())
        {
            result.insert(key, std::clamp(flex.toDouble(), 0.01, 1000.0));
        }
    }

    if (type == u"split")
    {
        const auto source = portableSource(node.value("data"_L1).toObject());
        if (!source || source->value("type"_L1).toString() == u"none")
        {
            skippedPanes = true;
            return {};
        }
        result.insert("data"_L1, *source);
        return result;
    }
    if (type != u"vertical" && type != u"horizontal")
    {
        skippedPanes |= !node.isEmpty();
        return {};
    }
    QJsonArray children;
    for (const auto &child : node.value("items"_L1).toArray())
    {
        if (auto portable = importedChatNode(child.toObject(), depth + 1,
                                             nodes, skippedPanes))
        {
            children.append(*portable);
        }
        if (nodes > MAX_SCENE_NODES)
        {
            return {};
        }
    }
    if (children.isEmpty())
    {
        return {};
    }
    result.insert("items"_L1, children);
    return result;
}

std::optional<QJsonObject> portableTheme(const QJsonObject &body,
                                         const QString &name, int &omitted)
{
    auto profile = customizationProfileFromTheme(body);
    if (!profile)
    {
        if (!QColor(body.value("colors"_L1)
                        .toObject()
                        .value("window"_L1)
                        .toObject()
                        .value("background"_L1)
                        .toString())
                 .isValid())
            return {};
        profile = customizationProfileFromClassicTheme(body, name, u"Dark"_s);
    }
    profile->name = name;
    if (!profile->wallpaperSource.isEmpty() || !profile->wallpaperId.isEmpty())
        omitted |= OMIT_WALLPAPER;
    profile->wallpaperSource.clear();
    profile->wallpaperId.clear();
    if (profile->baseTheme != u"Light" && profile->baseTheme != u"White" &&
        profile->baseTheme != u"Black")
        profile->baseTheme = u"Dark"_s;
    for (auto *font : {&profile->chatFontFamily, &profile->usernameFontFamily,
                       &profile->interfaceFontFamily})
    {
        *font = safeDisplayText(*font, 100);
        if (font->contains(u'/') || font->contains(u'\\') ||
            font->contains(u':'))
            font->clear();
    }
    auto theme = buildCustomizedTheme(*profile);
    theme.remove("$schema"_L1);
    return theme;
}

std::optional<SetupPackItem> sanitizedItem(SetupPackKind kind,
                                           const QString &name,
                                           const QJsonObject &body,
                                           int omitted = 0)
{
    const auto cleanName = safeDisplayText(name, nameLimit(kind));
    if (cleanName.isEmpty())
        return {};
    omitted =
        std::clamp(omitted, 0, OMIT_WALLPAPER | OMIT_FILTERS | OMIT_ICONS);
    std::optional<QJsonObject> safe;
    switch (kind)
    {
        case SetupPackKind::Scene:
            safe = portableScene(body, omitted);
            break;
        case SetupPackKind::Theme:
            safe = portableTheme(body, cleanName, omitted);
            break;
        case SetupPackKind::Command:
            if (auto command = decodePowerCommand(body))
            {
                command->name = cleanName;
                safe = encodePowerCommand(*command);
            }
            break;
    }
    return safe ? std::optional{SetupPackItem{kind, cleanName, std::move(*safe),
                                              omitted}}
                : std::nullopt;
}

ExpectedStr<QJsonObject> readObject(const QString &path, qsizetype maxBytes)
{
    const QFileInfo info(path);
    QFile file(path);
    if (info.isSymLink() || !info.isFile() || info.size() > maxBytes ||
        !file.open(QIODevice::ReadOnly))
    {
        return makeUnexpected(
            u"Select a readable, regular file within the size limit."_s);
    }
    const auto bytes = file.read(maxBytes + 1);
    const auto document = QJsonDocument::fromJson(bytes);
    if (bytes.size() > maxBytes || file.error() != QFileDevice::NoError ||
        !file.atEnd() || !document.isObject())
    {
        return makeUnexpected(
            u"The file is not valid JSON within the size limit."_s);
    }
    return document.object();
}

ExpectedStr<void> writeNewObject(const QString &path,
                                 const QJsonObject &document,
                                 qsizetype maxBytes)
{
    const QFileInfo target(path);
    if (path.isEmpty() || !target.dir().exists() || target.exists() ||
        target.isSymLink())
    {
        return makeUnexpected(
            u"Choose a new file name in a writable folder."_s);
    }
    const auto bytes = QJsonDocument(document).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (bytes.size() > maxBytes || !file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || QFileInfo::exists(path) ||
        !file.commit())
    {
        return makeUnexpected(
            u"Couldn’t save the file within the size limit."_s);
    }
    return {};
}

bool nameTaken(const QStringList &names, const QString &candidate)
{
    return names.contains(candidate, Qt::CaseInsensitive);
}

void appendSceneSources(const QJsonObject &node, QStringList &details)
{
    const auto type = node.value("type"_L1).toString();
    if (type == u"horizontal" || type == u"vertical")
    {
        const auto children = node.value("items"_L1).toArray();
        for (const auto &child : children)
        {
            appendSceneSources(child.toObject(), details);
        }
        return;
    }
    const auto source = node.value("data"_L1).toObject();
    const auto platform = source.value("type"_L1).toString();
    const auto display = [&](const QString &provider, const QString &name,
                             bool anonymous) {
        details << u"  %1 / %2%3"_s.arg(
            provider, name, anonymous ? u" (read only)"_s : QString{});
    };
    if (platform == u"multi")
    {
        details << u"  Multi chat"_s;
        const auto channels = source.value("children"_L1).toArray();
        for (const auto &child : channels)
        {
            const auto channel = child.toObject();
            display(channel.value("platform"_L1).toString(),
                    channel.value("channel"_L1).toString(),
                    channel.value("anonymous"_L1).toBool());
        }
    }
    else if (platform.isEmpty() || platform == u"none")
    {
        details << u"  Empty split"_s;
    }
    else
    {
        display(platform, source.value("name"_L1).toString(),
                source.value("anonymous"_L1).toBool());
    }
}

}  // namespace

QString setupPackKindLabel(SetupPackKind kind)
{
    switch (kind)
    {
        case SetupPackKind::Scene:
            return u"Workspace scene"_s;
        case SetupPackKind::Theme:
            return u"Theme"_s;
        case SetupPackKind::Command:
            return u"User command"_s;
    }
    return {};
}

QString setupPackItemSummary(const SetupPackItem &item)
{
    QStringList details;
    switch (item.kind)
    {
        case SetupPackKind::Scene: {
            const auto tabs = item.payload.value("tabs"_L1).toArray();
            details << u"%1 tabs with their channel splits and appearance."_s
                           .arg(tabs.size());
            int index = 0;
            for (const auto &value : tabs)
            {
                const auto tab = value.toObject();
                const auto title =
                    tab.value("title"_L1)
                        .toString(tab.value("previewTitle"_L1).toString());
                ++index;
                details << (title.isEmpty() ? u"Tab %1"_s.arg(index) : title);
                appendSceneSources(tab.value("splits2"_L1).toObject(), details);
            }
            break;
        }
        case SetupPackKind::Theme: {
            details << u"Colors, typography, and interface appearance."_s;
            if (const auto profile =
                    customizationProfileFromTheme(item.payload))
            {
                details << u"Chat background %1\nChat text %2\nAccent %3"_s.arg(
                    profile->chatBackground.name(),
                    profile->effectiveChatText().name(),
                    profile->accent.name());
                if (profile->useThemeFonts &&
                    !profile->chatFontFamily.isEmpty())
                {
                    details << u"Chat font %1"_s.arg(profile->chatFontFamily);
                }
            }
            break;
        }
        case SetupPackKind::Command:
            if (auto command = decodePowerCommand(item.payload))
            {
                for (const auto step : command->steps)
                    details << powerStepLabel(step);
                if (!command->noteTemplate.isEmpty())
                    details << u"Note template\n"_s + command->noteTemplate;
                if (!command->copyTemplate.isEmpty())
                    details << u"Copy template\n"_s + command->copyTemplate;
            }
            details
                << u"Set shortcuts on the destination computer after import."_s;
            break;
    }
    if (item.omitted & OMIT_WALLPAPER)
        details << u"Wallpaper media and references are omitted."_s;
    if (item.omitted & OMIT_FILTERS)
        details << u"Local filter assignments are omitted."_s;
    if (item.omitted & OMIT_ICONS)
        details << u"Custom group icons are replaced with folder icons."_s;
    return details.join(u'\n');
}

SetupPackCatalog loadSetupPackCatalog(const QString &directory,
                                      const Theme &theme)
{
    SetupPackCatalog result;
    const auto scenes = loadWorkspaceScenes(directory);
    result.unavailable[0] = !scenes;
    if (scenes)
    {
        for (const auto &value : *scenes)
        {
            const auto scene = value.toObject();
            const auto name = scene.value("name"_L1).toString();
            result.names[0].append(name);
            auto portable = sanitizedItem(SetupPackKind::Scene, name,
                                          scene.value("layout"_L1).toObject());
            if (portable)
                result.items.push_back(std::move(*portable));
            else
                result.issues.append(
                    u"Scene unavailable for export: %1. Packs support public channel splits and Multi chat."_s
                        .arg(safeDisplayText(name, 64)));
        }
    }
    else
        result.issues.append(scenes.error());

    const QFileInfo themeDirectory(theme.themesDirectory());
    result.unavailable[1] =
        !themeDirectory.isDir() || themeDirectory.isSymLink();
    for (const auto &descriptor : theme.availableThemeDescriptors())
    {
        result.names[1].append(descriptor.name);
        if (!descriptor.custom || result.unavailable[1])
            continue;
        const auto themeBody = readObject(descriptor.path, MAX_THEME_BYTES);
        auto portable = themeBody ? sanitizedItem(SetupPackKind::Theme,
                                                  descriptor.name, *themeBody)
                                  : std::nullopt;
        if (portable)
            result.items.push_back(std::move(*portable));
        else
            result.issues.append(u"Theme unavailable for export: %1."_s.arg(
                safeDisplayText(descriptor.name, 80)));
    }
    if (result.unavailable[1])
        result.issues.append(u"The MuggyRino themes folder is unavailable."_s);

    const auto commands = loadPowerCommands(directory);
    result.unavailable[2] = !commands;
    if (commands)
    {
        for (const auto &command : *commands)
        {
            result.names[2].append(command.name);
            if (auto portable =
                    sanitizedItem(SetupPackKind::Command, command.name,
                                  encodePowerCommand(command)))
            {
                result.items.push_back(std::move(*portable));
            }
        }
    }
    else
        result.issues.append(commands.error());
    return result;
}

ExpectedStr<SetupPackContents> readSetupPack(const QString &path)
{
    const auto document = readObject(path, MAX_PACK_BYTES);
    if (!document)
        return makeUnexpected(document.error());
    const auto items = document->value("items"_L1);
    if (document->value("format"_L1).toString() != u"muggyrino-setup-pack" ||
        document->value("version"_L1).toInt() != 1 || !items.isArray() ||
        items.toArray().size() > MAX_PACK_ITEMS)
    {
        return makeUnexpected(
            u"Choose a supported MuggyRino setup pack with at most 100 items."_s);
    }
    SetupPackContents result;
    int index = 0;
    for (const auto &value : items.toArray())
    {
        ++index;
        const auto row = value.toObject();
        const auto kind = decodeKind(row.value("kind"_L1).toString());
        const auto name = row.value("name"_L1).toString();
        auto item =
            kind ? sanitizedItem(*kind, name, row.value("body"_L1).toObject(),
                                 row.value("omitted"_L1).toInt())
                 : std::nullopt;
        if (item)
            result.items.push_back(std::move(*item));
        else
            result.issues.append(
                u"Skipped item %1 (%2). It uses an invalid or unsupported format."_s
                    .arg(index)
                    .arg(safeDisplayText(name, 80)));
    }
    return result;
}

ExpectedStr<ImportedChatTabs> readForkChatTabs(const QString &sourcePath)
{
    auto input = sourcePath.trimmed();
    if (input.size() >= 2 && input.startsWith(u'"') && input.endsWith(u'"'))
    {
        input = input.sliced(1, input.size() - 2);
    }
    if (input.startsWith(u"~/"))
    {
        input.replace(0, 1, QDir::homePath());
    }
    const QFileInfo source(input);
    if (input.isEmpty() || source.isSymLink() || !source.exists())
    {
        return makeUnexpected(u"Choose a profile folder or a saved chat layout file."_s);
    }
    auto path = source.absoluteFilePath();
    if (source.isDir())
    {
        const QDir root(source.canonicalFilePath());
        const QFileInfo settingsFolder(root.filePath(u"Settings"_s));
        path = root.filePath(u"window-layout.json"_s);
        if (settingsFolder.isDir() && !settingsFolder.isSymLink())
        {
            const auto nested = QDir(settingsFolder.absoluteFilePath())
                                    .filePath(u"window-layout.json"_s);
            if (QFileInfo::exists(nested))
            {
                path = nested;
            }
        }
        if (!QFileInfo::exists(path))
        {
            return makeUnexpected(
                u"Choose the profile or Settings folder containing window-layout.json."_s);
        }
    }
    const auto layout = readObject(path, MAX_PACK_BYTES);
    if (!layout)
    {
        return makeUnexpected(layout.error());
    }
    auto windows = layout->value("windows"_L1).toArray();
    if (windows.isEmpty() && layout->value("tabs"_L1).isArray())
    {
        windows.append(*layout);
    }
    if (windows.isEmpty())
    {
        return makeUnexpected(u"No saved chat windows were found in this layout."_s);
    }
    ImportedChatTabs imported;
    qsizetype tabCount = 0;
    qsizetype windowNumber = 0;
    for (const auto &windowValue : windows)
    {
        ++windowNumber;
        const auto window = windowValue.toObject();
        const auto tabs = window.value("tabs"_L1).toArray();
        tabCount += tabs.size();
        if (tabCount > MAX_IMPORT_TABS)
        {
            return makeUnexpected(u"Choose a layout with up to 512 saved tabs."_s);
        }
        const bool main = window.value("type"_L1).toString() == u"main";
        ImportedChatWindow group{
            main ? u"Main window"_s : u"Saved window %1"_s.arg(windowNumber),
            {}};
        for (const auto &tabValue : tabs)
        {
            const auto tab = tabValue.toObject();
            bool skippedInTab = false;
            int nodes = 0;
            const auto splits = importedChatNode(
                tab.value("splits2"_L1).toObject(), 0, nodes, skippedInTab);
            if (!splits || nodes > MAX_SCENE_NODES)
            {
                ++imported.skippedTabs;
                continue;
            }
            QJsonObject safeTab{{"splits2"_L1, *splits}};
            if (const auto title =
                    safeDisplayText(tab.value("title"_L1).toString(), 200);
                !title.isEmpty())
            {
                safeTab.insert("title"_L1, title);
            }
            copyColor(safeTab, tab, "tabColor"_L1);
            copyBooleans(safeTab, tab, {"selected"_L1});
            if (!validateWorkspaceSceneLayout({{"tabs"_L1, QJsonArray{safeTab}}}))
            {
                ++imported.skippedTabs;
                continue;
            }
            imported.skippedPanes |= skippedInTab;
            group.tabs.append(safeTab);
        }
        if (!group.tabs.isEmpty())
        {
            if (main)
            {
                imported.windows.insert(imported.windows.begin(), std::move(group));
            }
            else
            {
                imported.windows.push_back(std::move(group));
            }
        }
    }
    if (imported.windows.empty())
    {
        return makeUnexpected(u"No compatible public chat tabs were found."_s);
    }
    return imported;
}

ExpectedStr<QJsonObject> forkChatSelection(QJsonArray tabs)
{
    if (tabs.isEmpty())
    {
        return makeUnexpected(u"Select the chat tabs you want to open."_s);
    }
    qsizetype active = 0;
    for (qsizetype i = 0; i < tabs.size(); ++i)
    {
        if (tabs[i].toObject().value("selected"_L1).toBool())
        {
            active = i;
            break;
        }
    }
    for (qsizetype i = 0; i < tabs.size(); ++i)
    {
        auto tab = tabs[i].toObject();
        tab.insert("selected"_L1, i == active);
        tabs.replace(i, tab);
    }
    QJsonObject layout{{"tabs"_L1, std::move(tabs)}};
    if (!validateWorkspaceSceneLayout(layout))
    {
        return makeUnexpected(u"Select fewer tabs to fit in one MuggyRino window."_s);
    }
    return layout;
}

ExpectedStr<void> writeSetupPack(const QString &path,
                                 const std::vector<SetupPackItem> &items)
{
    if (items.empty() || items.size() > MAX_PACK_ITEMS)
    {
        return makeUnexpected(u"Select between 1 and 100 setup items."_s);
    }
    QJsonArray rows;
    for (const auto &item : items)
    {
        const auto safe =
            sanitizedItem(item.kind, item.name, item.payload, item.omitted);
        if (!safe)
            return makeUnexpected(
                u"An item is unavailable for export. Refresh the list and try again."_s);
        rows.append(QJsonObject{{"kind"_L1, encodeKind(safe->kind)},
                                {"name"_L1, safe->name},
                                {"body"_L1, safe->payload},
                                {"omitted"_L1, safe->omitted}});
    }
    return writeNewObject(path,
                          QJsonObject{{"format"_L1, u"muggyrino-setup-pack"_s},
                                      {"version"_L1, 1},
                                      {"items"_L1, rows}},
                          MAX_PACK_BYTES);
}

std::vector<SetupPackDestination> planSetupPackImport(
    const SetupPackCatalog &catalog, const std::vector<SetupPackItem> &items)
{
    std::vector<SetupPackDestination> destinations;
    auto names = catalog.names;
    for (const auto &item : items)
    {
        const auto index = static_cast<size_t>(item.kind);
        auto &used = names.at(index);
        if (catalog.unavailable.at(index))
        {
            destinations.push_back({{}, u"The destination is unavailable."_s});
            continue;
        }
        if ((item.kind == SetupPackKind::Scene &&
             used.size() >= MAX_WORKSPACE_SCENES) ||
            (item.kind == SetupPackKind::Command &&
             used.size() >= MAX_POWER_COMMANDS))
        {
            destinations.push_back(
                {{}, u"The destination has reached its item limit."_s});
            continue;
        }
        auto candidate = item.name;
        int suffix = 1;
        while (nameTaken(used, candidate))
        {
            const auto label = suffix == 1 ? u" (imported)"_s
                                           : u" (imported %1)"_s.arg(suffix);
            candidate =
                item.name.left(nameLimit(item.kind) - label.size()).trimmed() +
                label;
            ++suffix;
        }
        used.append(candidate);
        destinations.push_back({candidate, {}});
    }
    return destinations;
}

ExpectedStr<void> importSetupPackItem(const QString &directory, Theme &theme,
                                      const SetupPackItem &item,
                                      const QString &destination)
{
    auto safe =
        sanitizedItem(item.kind, destination, item.payload, item.omitted);
    if (!safe || safe->name != destination)
        return makeUnexpected(u"The selected setup item is no longer valid."_s);
    switch (safe->kind)
    {
        case SetupPackKind::Scene:
            return addWorkspaceScene(directory, destination, safe->payload);
        case SetupPackKind::Command: {
            auto command = decodePowerCommand(safe->payload);
            if (!command)
                return makeUnexpected(u"The command is invalid."_s);
            command->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            return editPowerCommand(directory, std::nullopt, command);
        }
        case SetupPackKind::Theme: {
            const QFileInfo folder(theme.themesDirectory());
            if (!folder.isDir() || folder.isSymLink())
                return makeUnexpected(
                    u"The MuggyRino themes folder is unavailable."_s);
            const QDir themes(folder.absoluteFilePath());
            QLockFile lock(themes.filePath(u".setup-pack.lock"_s));
            if (!lock.tryLock(0))
                return makeUnexpected(
                    u"The themes folder is busy or unwritable."_s);
            theme.reloadAvailableThemes();
            if (std::ranges::any_of(
                    theme.availableThemeDescriptors(), [&](const auto &entry) {
                        return entry.name.compare(destination,
                                                  Qt::CaseInsensitive) == 0;
                    }))
                return makeUnexpected(
                    u"A theme already uses the previewed name."_s);
            const auto file = themes.filePath(u"muggyrino-pack-%1.json"_s.arg(
                QUuid::createUuid().toString(QUuid::WithoutBraces)));
            const auto saved =
                writeNewObject(file, safe->payload, MAX_THEME_BYTES);
            if (saved)
                theme.reloadAvailableThemes();
            return saved;
        }
    }
    return makeUnexpected(u"The setup item type is unsupported."_s);
}

}  // namespace chatterino
