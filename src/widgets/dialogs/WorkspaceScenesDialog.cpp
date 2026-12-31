// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/WorkspaceScenesDialog.hpp"

#include "Application.hpp"
#include "common/WindowDescriptors.hpp"
#include "controllers/recording/ChatRecordingController.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Expected.hpp"
#include "util/SetupPack.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/layout/FlowLayout.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/splits/SplitInput.hpp"
#include "widgets/Window.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLockFile>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

constexpr int MAX_TABS = 64;
constexpr int MAX_SPLITS = 128;
constexpr int MAX_TREE_DEPTH = 24;
constexpr int MAX_SOURCES = 32;
constexpr qint64 MAX_FILE_BYTES = 2 * 1024 * 1024;

struct AppearanceField {
    QLatin1StringView key;
    QLatin1StringView label;
    int ChatAppearance::*member;
};

constexpr std::array APPEARANCE_FIELDS{
    AppearanceField{"textSize"_L1, "Chat text"_L1, &ChatAppearance::textSize},
    AppearanceField{"timestampSize"_L1, "Timestamps"_L1,
                    &ChatAppearance::timestampSize},
    AppearanceField{"lineSpacing"_L1, "Line spacing"_L1,
                    &ChatAppearance::lineSpacing},
    AppearanceField{"badgeSize"_L1, "Badges"_L1, &ChatAppearance::badgeSize},
    AppearanceField{"stillEmotes"_L1, "Still emotes"_L1,
                    &ChatAppearance::stillEmotes},
    AppearanceField{"backgroundDimming"_L1, "Background dimming"_L1,
                    &ChatAppearance::backgroundDimming},
    AppearanceField{"iconSize"_L1, "Control icons"_L1,
                    &ChatAppearance::iconSize},
};

struct SceneTransition {
    QPointer<Window> previous;
    QPointer<Window> applied;
    QJsonObject initialLayout;
};

SceneTransition &lastTransition()
{
    static SceneTransition transition;
    return transition;
}

QString filePath()
{
    return QDir(getApp()->getPaths().miscDirectory)
        .filePath(u"workspace-scenes.json"_s);
}

QJsonObject encodeAppearance(const ChatAppearance &appearance)
{
    QJsonObject encoded;
    for (const auto &field : APPEARANCE_FIELDS)
    {
        if (appearance.*field.member != 0)
        {
            encoded.insert(field.key, appearance.*field.member);
        }
    }
    return encoded;
}

ChatAppearance decodeAppearance(const QJsonObject &encoded)
{
    ChatAppearance appearance;
    for (const auto &field : APPEARANCE_FIELDS)
    {
        appearance.*field.member = encoded.value(field.key).toInt();
    }
    return appearance.normalized();
}

QJsonObject captureNode(SplitContainer::Node *node, QJsonObject encoded)
{
    if (node->getType() == SplitContainer::Node::Type::Split)
    {
        auto *split = node->getSplit();
        auto data = encoded.value("data"_L1).toObject();
        // These values are refreshed by the provider. The login identifies the scene.
        data.remove("roomID"_L1);
        data.remove("userID"_L1);
        data.remove("channelID"_L1);
        encoded.insert("data"_L1, data);

        const auto local = encodeAppearance(
            split->appearanceAtScope(ChatAppearanceScope::Split));
        if (!local.isEmpty())
        {
            encoded.insert("sceneAppearance"_L1, local);
        }
        if (split->readingViewEnabled())
        {
            encoded.insert("readingView"_L1, true);
        }
        return encoded;
    }

    const auto &children = node->getChildren();
    const auto items = encoded.value("items"_L1).toArray();
    if (!children.empty())
    {
        QJsonArray annotated;
        for (qsizetype index = 0; index < items.size(); ++index)
        {
            annotated.append(
                captureNode(children[index].get(), items[index].toObject()));
        }
        encoded.insert("items"_L1, annotated);
    }
    return encoded;
}

QJsonObject captureLayout(Window &window)
{
    QJsonArray tabs;
    QJsonArray groups;
    auto &notebook = window.getNotebook();
    for (const auto &group : notebook.tabGroups())
    {
        groups.append(QJsonObject{
            {"id"_L1, group.id},
            {"name"_L1, group.name},
            {"colorMode"_L1, group.colorMode},
            {"color"_L1, group.color.isValid()
                             ? group.color.name(QColor::HexArgb)
                             : QString{}},
            {"icon"_L1, group.icon},
            {"collapsed"_L1, group.collapsed},
            {"muted"_L1, group.muted},
            {"openMenuOnClick"_L1, group.openMenuOnClick},
        });
    }
    for (int index = 0; index < notebook.getPageCount(); ++index)
    {
        auto *tab = qobject_cast<SplitContainer *>(notebook.getPageAt(index));
        if (!tab)
        {
            continue;
        }
        QJsonObject encoded;
        WindowManager::encodeTab(tab, tab == notebook.getSelectedPage(),
                                 encoded);
        encoded.insert("previewTitle"_L1, tab->getTab()->getTitle().left(200));
        encoded.insert("splits2"_L1,
                       captureNode(tab->getBaseNode(),
                                   encoded.value("splits2"_L1).toObject()));
        tabs.append(encoded);
    }
    return {{"tabs"_L1, tabs}, {"groups"_L1, groups}};
}

bool validSourceList(const QJsonArray &list)
{
    if (list.size() > MAX_SOURCES)
    {
        return false;
    }
    return std::ranges::all_of(list, [](const QJsonValue &item) {
        const auto source = item.toObject();
        const auto platform = source.value("platform"_L1).toString().toLower();
        const auto name = source.value("channel"_L1).toString();
        return (platform == u"twitch" || platform == u"kick" ||
                platform == u"youtube" || platform == u"tiktok") &&
               !name.trimmed().isEmpty() && name.size() <= 512 &&
               !name.contains(u'\n') && !name.contains(u'\r');
    });
}

bool validNode(const QJsonObject &node, int depth, int &splitCount)
{
    if (depth > MAX_TREE_DEPTH)
    {
        return false;
    }
    const auto kind = node.value("type"_L1).toString();
    if (kind.isEmpty() && depth == 0)
    {
        return !node.contains("items"_L1) && !node.contains("data"_L1);
    }
    if (kind == u"split")
    {
        const auto source = node.value("data"_L1).toObject();
        const auto provider = source.value("type"_L1).toString().toLower();
        const auto name = source.value("name"_L1).toString();
        const auto activity = source.value("activity"_L1).toObject();
        static const QSet<QString> providers{
            u"twitch"_s,   u"kick"_s,     u"youtube"_s, u"tiktok"_s,
            u"activity"_s, u"watching"_s, u"automod"_s, u"mentions"_s,
            u"whispers"_s, u"live"_s,     u"misc"_s,    u"multi"_s,
            u"none"_s,     u"direct"_s};
        const auto filters = node.value("filters"_L1).toArray();
        return ++splitCount <= MAX_SPLITS && providers.contains(provider) &&
               name.size() <= 512 && !name.contains(u'\n') &&
               !name.contains(u'\r') && filters.size() <= MAX_SOURCES &&
               std::ranges::all_of(
                   filters,
                   [](const QJsonValue &filter) {
                       return !QUuid(filter.toString()).isNull();
                   }) &&
               validSourceList(source.value("children"_L1).toArray()) &&
               validSourceList(activity.value("channels"_L1).toArray());
    }
    const auto children = node.value("items"_L1).toArray();
    return (kind == u"vertical" || kind == u"horizontal") &&
           !children.isEmpty() && children.size() <= MAX_SPLITS &&
           std::ranges::all_of(children, [&](const QJsonValue &child) {
               return child.isObject() &&
                      validNode(child.toObject(), depth + 1, splitCount);
           });
}

bool validLayout(const QJsonObject &layout)
{
    const auto tabs = layout.value("tabs"_L1).toArray();
    const auto groups = layout.value("groups"_L1).toArray();
    if (tabs.isEmpty() || tabs.size() > MAX_TABS || groups.size() > MAX_TABS)
    {
        return false;
    }
    QSet<QString> groupIds;
    for (const auto &groupValue : groups)
    {
        const auto group = groupValue.toObject();
        const auto id = group.value("id"_L1).toString();
        if (id.isEmpty() || id.size() > 64 || groupIds.contains(id) ||
            group.value("name"_L1).toString().size() > 160)
        {
            return false;
        }
        groupIds.insert(id);
    }
    int splitCount = 0;
    return std::ranges::all_of(tabs, [&](const QJsonValue &item) {
        const auto tab = item.toObject();
        const auto group = tab.value("groupId"_L1).toString();
        return item.isObject() &&
               (group.isEmpty() || groupIds.contains(group)) &&
               tab.value("title"_L1).toString().size() <= 240 &&
               tab.value("splits2"_L1).isObject() &&
               validNode(tab.value("splits2"_L1).toObject(), 0, splitCount);
    });
}

bool validName(const QString &name)
{
    return !name.isEmpty() && name == name.trimmed() && name.size() <= 64 &&
           std::ranges::none_of(name, [](QChar ch) {
               return ch.category() == QChar::Other_Control;
           });
}

ExpectedStr<QJsonArray> readScenes(const QString &path)
{
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            u"Workspace Scenes needs a regular profile file."_s);
    }
    if (!info.exists())
    {
        return QJsonArray{};
    }

    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_FILE_BYTES)
    {
        return makeUnexpected(u"Could not read Workspace Scenes."_s);
    }
    const auto bytes = file.read(MAX_FILE_BYTES + 1);
    const auto doc = QJsonDocument::fromJson(bytes);
    const auto root = doc.object();
    const auto value = root.value("scenes"_L1);
    const auto entries = value.toArray();
    if (bytes.size() > MAX_FILE_BYTES || !file.atEnd() ||
        file.error() != QFileDevice::NoError || !doc.isObject() ||
        root.value("version"_L1).toInt() != 1 || !value.isArray() ||
        entries.size() > MAX_WORKSPACE_SCENES)
    {
        return makeUnexpected(u"The Workspace Scenes file is invalid."_s);
    }
    QSet<QString> names;
    for (const auto &value : entries)
    {
        const auto entry = value.toObject();
        const auto name = entry.value("name"_L1).toString();
        const auto key = name.toCaseFolded();
        if (!validName(name) || names.contains(key) ||
            !validLayout(entry.value("layout"_L1).toObject()))
        {
            return makeUnexpected(u"The Workspace Scenes file is invalid."_s);
        }
        names.insert(key);
    }
    return entries;
}

ExpectedStr<void> saveScenes(const QString &path, const QJsonArray &entries)
{
    const auto bytes =
        QJsonDocument(QJsonObject{{"version"_L1, 1}, {"scenes"_L1, entries}})
            .toJson(QJsonDocument::Compact);
    if (bytes.size() > MAX_FILE_BYTES)
    {
        return makeUnexpected(
            u"Workspace Scenes has reached its storage limit."_s);
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not save Workspace Scenes."_s);
    }
    return {};
}

qsizetype entryNamed(const QJsonArray &entries, const QString &name)
{
    for (qsizetype index = 0; index < entries.size(); ++index)
    {
        if (entries[index].toObject().value("name"_L1).toString().compare(
                name, Qt::CaseInsensitive) == 0)
        {
            return index;
        }
    }
    return -1;
}

QString sourcesText(const QJsonArray &channels)
{
    QStringList sources;
    for (const auto &value : channels)
    {
        const auto source = value.toObject();
        auto label = u"%1 / %2"_s.arg(source.value("platform"_L1).toString(),
                                      source.value("channel"_L1).toString());
        if (source.value("anonymous"_L1).toBool())
        {
            label += u" (read only)"_s;
        }
        sources.append(label);
    }
    return sources.join(u", "_s);
}

QString appearanceText(const QJsonObject &node)
{
    const auto appearance =
        decodeAppearance(node.value("sceneAppearance"_L1).toObject());
    QStringList settings;
    for (const auto &field : APPEARANCE_FIELDS)
    {
        const int value = appearance.*field.member;
        if (value != 0)
        {
            if (field.member == &ChatAppearance::stillEmotes)
            {
                settings.append(QString(field.label));
            }
            else
            {
                const auto suffix = field.member == &ChatAppearance::lineSpacing
                                        ? u" px"_s
                                        : u"%"_s;
                settings.append(u"%1 %2%3"_s.arg(QString(field.label))
                                    .arg(value)
                                    .arg(suffix));
            }
        }
    }
    if (node.value("readingView"_L1).toBool())
    {
        settings.append(u"Reading View on"_s);
    }
    return settings.isEmpty() ? u"Channel and app defaults"_s
                              : settings.join(u", "_s);
}

void describeNode(const QJsonObject &node, const QString &indent,
                  const QHash<QUuid, QString> &filterNames, QStringList &lines,
                  bool includeSettings)
{
    const auto kind = node.value("type"_L1).toString();
    if (kind == u"vertical" || kind == u"horizontal")
    {
        const auto items = node.value("items"_L1).toArray();
        const bool showGroup = includeSettings || items.size() > 1;
        if (showGroup)
        {
            lines.append(indent + (kind == u"vertical" ? u"Stacked splits"_s
                                                       : u"Side-by-side splits"_s));
        }
        const auto childIndent = showGroup ? indent + u"  "_s : indent;
        for (const auto &item : items)
        {
            describeNode(item.toObject(), childIndent, filterNames, lines,
                         includeSettings);
        }
        return;
    }
    if (kind != u"split")
    {
        lines.append(indent + u"Empty tab"_s);
        return;
    }
    const auto source = node.value("data"_L1).toObject();
    const auto provider = source.value("type"_L1).toString();
    auto label = provider;
    if (const auto name = source.value("name"_L1).toString(); !name.isEmpty())
    {
        label += u" / "_s + name;
    }
    if (source.value("anonymous"_L1).toBool())
    {
        label += u" (read only)"_s;
    }
    lines.append(indent + label);

    if (provider == u"multi")
    {
        const auto channels = source.value("children"_L1).toArray();
        lines.append(indent + u"Sources: "_s + sourcesText(channels));
        const auto active = source.value("activeIndex"_L1).toInt(-1);
        if (active >= 0 && active < channels.size())
        {
            lines.append(
                indent + u"Send to: "_s +
                channels[active].toObject().value("channel"_L1).toString());
        }
    }
    else if (provider == u"activity")
    {
        const auto config = source.value("activity"_L1).toObject();
        lines.append(
            indent + u"Sources: "_s +
            (config.value("allOpen"_L1).toBool(true)
                 ? u"All open chats"_s
                 : sourcesText(config.value("channels"_L1).toArray())));
    }
    else if (provider == u"automod")
    {
        const auto room = source.value("autoModChannel"_L1).toString();
        lines.append(indent + u"AutoMod channel: "_s +
                     (room.isEmpty() ? u"All channels"_s : room));
    }
    if (!includeSettings)
    {
        return;
    }
    if (node.value("moderationMode"_L1).toBool())
    {
        lines.append(indent + u"Moderation mode on"_s);
    }

    QStringList filters;
    for (const auto &filter : node.value("filters"_L1).toArray())
    {
        const auto name = filterNames.constFind(QUuid(filter.toString()));
        filters.append(name == filterNames.cend()
                           ? u"Unavailable filter (%1)"_s.arg(filter.toString())
                           : name.value());
    }
    lines.append(indent + u"Filters: "_s +
                 (filters.isEmpty() ? u"None"_s : filters.join(u", "_s)));
    lines.append(indent + u"Appearance: "_s + appearanceText(node));
}

QString describeLayout(const QJsonObject &layout,
                       const QHash<QUuid, QString> &filterNames,
                       bool includeSettings = true)
{
    QStringList lines;
    QHash<QString, QString> groupNames;
    bool hasCustomIcon = false;
    for (const auto &value : layout.value("groups"_L1).toArray())
    {
        const auto group = value.toObject();
        const auto id = group.value("id"_L1).toString();
        groupNames.insert(id, group.value("name"_L1).toString());
        hasCustomIcon |= group.value("icon"_L1).toString() == u"custom";
    }
    const auto tabs = layout.value("tabs"_L1).toArray();
    lines.append(tabs.size() == 1 ? u"1 tab"_s : u"%1 tabs"_s.arg(tabs.size()));
    int index = 0;
    for (const auto &value : tabs)
    {
        const auto tab = value.toObject();
        auto title = tab.value("previewTitle"_L1).toString();
        if (title.isEmpty())
        {
            title = tab.value("title"_L1).toString(u"Untitled"_s);
        }
        lines.append(QString{});
        auto heading = u"%1. %2"_s.arg(++index).arg(title);
        if (tab.value("selected"_L1).toBool())
        {
            heading += u" (selected)"_s;
        }
        const auto group = tab.value("groupId"_L1).toString();
        if (!group.isEmpty())
        {
            const auto name = groupNames.value(group);
            heading += u" · Group: "_s + (name.isEmpty() ? u"Unnamed"_s : name);
        }
        const auto color = tab.value("tabColor"_L1).toString();
        if (!color.isEmpty())
        {
            heading += u" · Tab color: "_s + color;
        }
        lines.append(heading);
        describeNode(tab.value("splits2"_L1).toObject(), u"  "_s, filterNames,
                     lines, includeSettings);
    }
    if (hasCustomIcon)
    {
        lines.append(QString{});
        lines.append(
            u"Custom tab group images use a folder icon when a scene opens."_s);
    }
    return lines.join(u'\n');
}

WindowDescriptor decodeLayout(const QJsonObject &layout)
{
    WindowDescriptor result{};
    result.type_ = WindowType::Popup;
    QHash<QString, QString> ids;
    for (const auto &value : layout.value("groups"_L1).toArray())
    {
        const auto group = value.toObject();
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        ids.insert(group.value("id"_L1).toString(), id);
        auto icon = group.value("icon"_L1).toString();
        if (icon == u"custom")
        {
            icon = u"folder"_s;
        }
        result.tabGroups_.push_back({
            .id_ = id,
            .name_ = group.value("name"_L1).toString(),
            .colorMode_ = group.value("colorMode"_L1).toString(),
            .color_ = group.value("color"_L1).toString(),
            .icon_ = icon,
            .collapsed_ = group.value("collapsed"_L1).toBool(),
            .muted_ = group.value("muted"_L1).toBool(),
            .openMenuOnClick_ = group.value("openMenuOnClick"_L1).toBool(),
        });
    }
    for (const auto &value : layout.value("tabs"_L1).toArray())
    {
        auto tab = TabDescriptor::loadFromJSON(value.toObject());
        tab.groupId_ = ids.value(tab.groupId_);
        result.tabs_.push_back(std::move(tab));
    }
    return result;
}

void collectLiveSplits(SplitContainer::Node *node, QList<Split *> &result)
{
    if (node->getType() == SplitContainer::Node::Type::Split)
    {
        result.append(node->getSplit());
        return;
    }
    for (const auto &child : node->getChildren())
    {
        collectLiveSplits(child.get(), result);
    }
}

void collectSavedSplits(const QJsonObject &node, QList<QJsonObject> &result)
{
    if (node.value("type"_L1).toString() == u"split")
    {
        result.append(node);
        return;
    }
    for (const auto &child : node.value("items"_L1).toArray())
    {
        collectSavedSplits(child.toObject(), result);
    }
}

void restoreSplitAppearance(SplitContainer &tab, const QJsonObject &source)
{
    QList<Split *> splits;
    QList<QJsonObject> appearance;
    collectLiveSplits(tab.getBaseNode(), splits);
    collectSavedSplits(source.value("splits2"_L1).toObject(), appearance);
    if (splits.size() != appearance.size())
    {
        return;
    }
    for (qsizetype index = 0; index < splits.size(); ++index)
    {
        const auto &node = appearance.at(index);
        auto *split = splits.at(index);
        const auto settings =
            decodeAppearance(node.value("sceneAppearance"_L1).toObject());
        split->setAppearanceAtScope(ChatAppearanceScope::Split, settings,
                                    false);
        if (node.value("readingView"_L1).toBool())
        {
            split->toggleReadingView();
        }
    }
}

QJsonObject layoutFingerprint(QJsonObject layout)
{
    QJsonArray tabs;
    for (const auto &value : layout.value("tabs"_L1).toArray())
    {
        auto tab = value.toObject();
        tab.remove("selected"_L1);
        tab.remove("previewTitle"_L1);
        tabs.append(tab);
    }
    layout.insert("tabs"_L1, tabs);
    return layout;
}

QString unsavedWork(Window &window)
{
    auto &notebook = window.getNotebook();
    for (int index = 0; index < notebook.getPageCount(); ++index)
    {
        auto *tab = qobject_cast<SplitContainer *>(notebook.getPageAt(index));
        if (!tab)
        {
            continue;
        }
        auto *recordings = getApp()->getChatRecordings();
        if (recordings && recordings->isActive(tab))
        {
            return u"an active recording"_s;
        }
        for (auto *split : tab->getSplits())
        {
            const auto *input = split->findChild<SplitInput *>(
                QString(), Qt::FindDirectChildrenOnly);
            if (input && !input->getInputText().isEmpty())
            {
                return u"an unsent draft"_s;
            }
        }
    }
    return {};
}

void activate(Window &window)
{
    if (window.isMinimized())
    {
        window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
    }
    window.show();
    window.raise();
    window.activateWindow();
}

class WorkspaceScenesDialog final : public QDialog
{
public:
    explicit WorkspaceScenesDialog(Window *window)
        : QDialog(window)
        , window_(window)
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Workspace Scenes"_s);
        this->setPalette(getTheme()->palette);
        this->resize(800, 500);

        auto *layout = new QVBoxLayout(this);
        auto *sceneRow = new QFormLayout;
        this->scenes_ = new QComboBox(this);
        auto *sceneLabel = new QLabel(u"Saved &scene"_s, this);
        sceneLabel->setBuddy(this->scenes_);
        sceneRow->addRow(sceneLabel, this->scenes_);
        layout->addLayout(sceneRow);

        auto *notice = new QLabel(
            u"Open a scene in a new window. The current window stays open. "
            "Scenes remember tabs, splits, filter assignments and split-only "
            "appearance. Your global settings and accounts stay in use."_s,
            this);
        notice->setWordWrap(true);
        layout->addWidget(notice);

        auto *comparison = new QSplitter(this);
        this->current_ = addPreview(comparison, u"Current window"_s);
        this->preview_ = addPreview(comparison, u"Scene preview"_s);
        layout->addWidget(comparison, 1);

        this->status_ = new QLabel(this);
        this->status_->setTextFormat(Qt::PlainText);
        this->status_->setWordWrap(true);
        layout->addWidget(this->status_);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        this->save_ = buttons->addButton(u"Save current…"_s,
                                         QDialogButtonBox::ActionRole);
        this->forget_ = buttons->addButton(u"Forget scene…"_s,
                                           QDialogButtonBox::ActionRole);
        this->undo_ = buttons->addButton(u"Undo last open"_s,
                                         QDialogButtonBox::ActionRole);
        this->open_ =
            buttons->addButton(u"Open scene"_s, QDialogButtonBox::ActionRole);
        this->open_->setAutoDefault(false);
        layout->addWidget(buttons);

        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(this->scenes_, &QComboBox::currentIndexChanged, this,
                &WorkspaceScenesDialog::showComparison);
        connect(this->save_, &QPushButton::clicked, this,
                &WorkspaceScenesDialog::saveCurrent);
        connect(this->forget_, &QPushButton::clicked, this,
                &WorkspaceScenesDialog::forget);
        connect(this->undo_, &QPushButton::clicked, this, [this] {
            undoWorkspaceScene(this->window_);
            this->updateButtons();
        });
        connect(this->open_, &QPushButton::clicked, this,
                &WorkspaceScenesDialog::openScene);
        this->reload();
    }

private:
    static QPlainTextEdit *addPreview(QSplitter *splitter, const QString &title)
    {
        auto *pane = new QWidget(splitter);
        auto *layout = new QVBoxLayout(pane);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(new QLabel(title, pane));
        auto *preview = new QPlainTextEdit(pane);
        preview->setAccessibleName(title);
        preview->setReadOnly(true);
        preview->setUndoRedoEnabled(false);
        layout->addWidget(preview);
        return preview;
    }

    QString selected() const
    {
        return this->scenes_->currentData().toString();
    }

    void reload(const QString &selected = {})
    {
        QSignalBlocker blocker(this->scenes_);
        this->scenes_->clear();
        const auto result = readScenes(filePath());
        this->entries_ = result ? *result : QJsonArray{};
        this->readable_ = result.has_value();
        this->status_->setText(
            result ? (result->isEmpty() ? u"No workspace scenes saved yet."_s
                                        : QString{})
                   : result.error());
        for (const auto &value : this->entries_)
        {
            const auto name = value.toObject().value("name"_L1).toString();
            this->scenes_->addItem(name, name);
        }
        if (!selected.isEmpty())
        {
            const int index = this->scenes_->findData(selected);
            if (index >= 0)
            {
                this->scenes_->setCurrentIndex(index);
            }
        }
        this->showComparison();
    }

    void updateButtons()
    {
        const bool canEdit = this->readable_ && getSettings()->isSaveEnabled();
        const bool selected = !this->selected().isEmpty();
        this->save_->setEnabled(canEdit &&
                                this->entries_.size() < MAX_WORKSPACE_SCENES);
        this->forget_->setEnabled(canEdit && selected);
        this->open_->setEnabled(this->readable_ && selected);
        const auto &last = lastTransition();
        this->undo_->setEnabled(last.applied != nullptr &&
                                last.previous != nullptr);
    }

    void showComparison()
    {
        QHash<QUuid, QString> filterNames;
        for (const auto &record : getSettings()->filterRecords.raw())
        {
            if (record)
            {
                filterNames.insert(record->getId(), record->getName());
            }
        }
        if (this->window_)
        {
            this->current_->setPlainText(
                describeLayout(captureLayout(*this->window_), filterNames));
        }
        const auto index = entryNamed(this->entries_, this->selected());
        this->preview_->setPlainText(
            index < 0
                ? u"Save the current window or choose a scene to preview."_s
                : describeLayout(this->entries_[index]
                                     .toObject()
                                     .value("layout"_L1)
                                     .toObject(),
                                 filterNames));
        this->updateButtons();
    }

    void saveCurrent()
    {
        if (!this->window_ || !getSettings()->isSaveEnabled())
        {
            return;
        }
        bool accepted = false;
        const auto name = QInputDialog::getText(
                              this, u"Save Workspace Scene"_s, u"Scene name"_s,
                              QLineEdit::Normal, {}, &accepted)
                              .trimmed();
        if (!accepted)
        {
            return;
        }
        if (!validName(name))
        {
            this->status_->setText(
                u"Enter a scene name of up to 64 characters."_s);
            return;
        }
        const auto layout = captureLayout(*this->window_);
        if (!validLayout(layout))
        {
            this->status_->setText(
                u"This window exceeds scene limits or has an unsupported split."_s);
            return;
        }

        QLockFile lock(filePath() + u".lock"_s);
        if (!lock.tryLock(0))
        {
            this->status_->setText(u"Workspace Scenes is busy. Try again."_s);
            return;
        }
        auto entries = readScenes(filePath());
        if (!entries)
        {
            this->status_->setText(entries.error());
            return;
        }
        if (entries->size() >= MAX_WORKSPACE_SCENES)
        {
            this->status_->setText(
                u"Forget a scene to make room for a new one."_s);
            return;
        }
        if (entryNamed(*entries, name) >= 0)
        {
            this->status_->setText(u"A scene already has that name."_s);
            return;
        }
        entries->append(QJsonObject{{"name"_L1, name}, {"layout"_L1, layout}});
        if (const auto saved = saveScenes(filePath(), *entries); !saved)
        {
            this->status_->setText(saved.error());
            return;
        }
        this->reload(name);
        this->status_->setText(u"Workspace scene saved."_s);
    }

    void forget()
    {
        const auto name = this->selected();
        if (name.isEmpty() || !getSettings()->isSaveEnabled() ||
            QMessageBox::question(this, u"Forget scene?"_s,
                                  u"Remove this saved workspace scene?"_s,
                                  QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) != QMessageBox::Yes)
        {
            return;
        }

        QLockFile lock(filePath() + u".lock"_s);
        if (!lock.tryLock(0))
        {
            this->status_->setText(u"Workspace Scenes is busy. Try again."_s);
            return;
        }
        auto entries = readScenes(filePath());
        if (!entries)
        {
            this->status_->setText(entries.error());
            return;
        }
        const auto index = entryNamed(*entries, name);
        if (index >= 0)
        {
            entries->removeAt(index);
            if (const auto saved = saveScenes(filePath(), *entries); !saved)
            {
                this->status_->setText(saved.error());
                return;
            }
        }
        this->reload();
    }

    void openScene()
    {
        const auto index = entryNamed(this->entries_, this->selected());
        if (!this->window_ || index < 0)
        {
            return;
        }
        const auto layout =
            this->entries_[index].toObject().value("layout"_L1).toObject();
        const auto tabs = layout.value("tabs"_L1).toArray();
        auto &opened = getApp()->getWindows()->openWorkspaceScene(
            decodeLayout(layout),
            [&tabs](SplitContainer &tab, size_t position) {
                restoreSplitAppearance(tab, tabs[position].toObject());
            });
        opened.resize(this->window_->size());
        lastTransition() = {
            this->window_,
            &opened,
            layoutFingerprint(captureLayout(opened)),
        };
        this->accept();
        activate(opened);
    }

    QPointer<Window> window_;
    QJsonArray entries_;
    QComboBox *scenes_{};
    QPlainTextEdit *current_{};
    QPlainTextEdit *preview_{};
    QLabel *status_{};
    QPushButton *save_{};
    QPushButton *forget_{};
    QPushButton *open_{};
    QPushButton *undo_{};
    bool readable_ = false;
};

}  // namespace

bool validateWorkspaceSceneLayout(const QJsonObject &layout)
{
    return validLayout(layout);
}

ExpectedStr<QJsonArray> loadWorkspaceScenes(const QString &directory)
{
    const QFileInfo info(directory);
    if (directory.isEmpty() || !info.isDir() || info.isSymLink())
    {
        return makeUnexpected(QStringLiteral("The MuggyRino profile is unavailable."));
    }
    return readScenes(QDir(directory).filePath(QStringLiteral("workspace-scenes.json")));
}

ExpectedStr<void> addWorkspaceScene(const QString &directory, const QString &name,
                                   const QJsonObject &layout)
{
    const QFileInfo info(directory);
    if (directory.isEmpty() || !info.isDir() || info.isSymLink() ||
        !validName(name) || !validLayout(layout))
    {
        return makeUnexpected(QStringLiteral("The scene or its profile destination is invalid."));
    }
    const auto path = QDir(directory).filePath(QStringLiteral("workspace-scenes.json"));
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return makeUnexpected(QStringLiteral("The workspace scene store is busy or unwritable."));
    }
    auto entries = readScenes(path);
    if (!entries)
    {
        return makeUnexpected(entries.error());
    }
    if (entries->size() >= MAX_WORKSPACE_SCENES)
    {
        return makeUnexpected(QStringLiteral("Workspace Scenes has reached its storage limit."));
    }
    if (entryNamed(*entries, name) >= 0)
    {
        return makeUnexpected(QStringLiteral("A workspace scene already uses that name."));
    }
    entries->append(QJsonObject{{QStringLiteral("name"), name},
                                {QStringLiteral("layout"), layout}});
    return saveScenes(path, *entries);
}

void showWorkspaceScenes(Window *window)
{
    if (window != nullptr)
    {
        auto *dialog = new WorkspaceScenesDialog(window);
        dialog->show();
    }
}

namespace {

QString importedTabTitle(const QJsonObject &tab)
{
    if (auto title = tab.value("title"_L1).toString(); !title.isEmpty())
    {
        return title;
    }
    auto node = tab.value("splits2"_L1).toObject();
    while (node.value("type"_L1).toString() != u"split")
    {
        const auto children = node.value("items"_L1).toArray();
        if (children.isEmpty())
        {
            return u"Chat tab"_s;
        }
        node = children.first().toObject();
    }
    const auto source = node.value("data"_L1).toObject();
    const auto channels = source.value("children"_L1).toArray();
    const auto name = channels.isEmpty()
                          ? source.value("name"_L1).toString()
                          : channels.first().toObject().value("channel"_L1).toString();
    return name.isEmpty() ? u"Chat tab"_s : name;
}

class ForkChatImportDialog final : public QDialog
{
public:
    ForkChatImportDialog(Window *window, QDialog *parent)
        : QDialog(parent)
        , window_(window)
    {
        this->setObjectName(u"MuggyRinoReviewImportedTabs"_s);
        this->setWindowTitle(u"Preview chat tabs"_s);
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowModality(Qt::WindowModal);

        auto *layout = new QVBoxLayout(this);
        auto *help = new QLabel(
            u"Choose an old profile folder or a saved window-layout.json file. Selected chats open in a separate MuggyRino window."_s,
            this);
        help->setWordWrap(true);
        layout->addWidget(help);

        this->path_ = new QLineEdit(this);
        this->path_->setObjectName(u"forkChatLayoutPath"_s);
        this->path_->setAccessibleName(u"Profile folder or layout file"_s);
        this->path_->setPlaceholderText(u"Paste a profile folder or layout file path"_s);
        layout->addWidget(this->path_);

        auto *sourceActions = new FlowLayout(FlowLayout::Options{0, 6, 6});
        layout->addLayout(sourceActions);
        auto *folder = new QPushButton(u"Choose folder…"_s, this);
        auto *file = new QPushButton(u"Choose file…"_s, this);
        auto *load = new QPushButton(u"Preview"_s, this);
        for (auto *button : {folder, file, load})
        {
            button->setAutoDefault(false);
            sourceActions->addWidget(button);
        }

        this->sourceStatus_ = new QLabel(this);
        this->sourceStatus_->setObjectName(u"forkChatSourceStatus"_s);
        this->sourceStatus_->setTextFormat(Qt::PlainText);
        this->sourceStatus_->setWordWrap(true);
        this->sourceStatus_->hide();
        layout->addWidget(this->sourceStatus_);

        this->tabs_ = new QListWidget(this);
        this->tabs_->setObjectName(u"forkChatTabs"_s);
        this->tabs_->setAccessibleName(u"Compatible chat tabs"_s);
        this->tabs_->setMinimumHeight(70);
        layout->addWidget(this->tabs_, 2);
        this->selection_ = new QPushButton(u"Select all"_s, this);
        this->selection_->setAutoDefault(false);
        this->selection_->setEnabled(false);
        layout->addWidget(this->selection_, 0, Qt::AlignLeft);

        this->preview_ = new QPlainTextEdit(this);
        this->preview_->setAccessibleName(u"Selected tab preview"_s);
        this->preview_->setPlaceholderText(u"Select a tab to review its rooms and splits."_s);
        this->preview_->setReadOnly(true);
        this->preview_->setMinimumHeight(56);
        layout->addWidget(this->preview_, 1);

        this->selectionStatus_ = new QLabel(this);
        this->selectionStatus_->setTextFormat(Qt::PlainText);
        this->selectionStatus_->setWordWrap(true);
        this->selectionStatus_->hide();
        layout->addWidget(this->selectionStatus_);
        auto *actions = new QFormLayout;
        actions->setRowWrapPolicy(QFormLayout::WrapLongRows);
        actions->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        actions->setContentsMargins(0, 0, 0, 0);
        auto *cancel = new QPushButton(u"Cancel"_s, this);
        cancel->setDefault(true);
        this->open_ = new QPushButton(u"Open tabs"_s, this);
        this->open_->setAutoDefault(false);
        this->open_->setObjectName(u"forkChatOpenSelected"_s);
        this->open_->setEnabled(false);
        auto *openRow = new QHBoxLayout;
        openRow->addStretch();
        openRow->addWidget(this->open_);
        actions->addRow(cancel, openRow);
        layout->addLayout(actions);

        QObject::connect(this->path_, &QLineEdit::textChanged, this,
                         [this] { this->clearPreview(); });
        QObject::connect(this->path_, &QLineEdit::returnPressed, this,
                         [this] { this->loadPreview(); });
        QObject::connect(folder, &QPushButton::clicked, this,
                         [this] { this->browse(QFileDialog::Directory); });
        QObject::connect(file, &QPushButton::clicked, this,
                         [this] { this->browse(QFileDialog::ExistingFile); });
        QObject::connect(load, &QPushButton::clicked, this,
                         [this] { this->loadPreview(); });
        QObject::connect(this->tabs_, &QListWidget::itemChanged, this,
                         [this] { this->updateSelection(); });
        QObject::connect(this->tabs_, &QListWidget::currentItemChanged, this,
                         [this](QListWidgetItem *item) {
            this->preview_->setPlainText(item ? describeLayout(
                {{"tabs"_L1, QJsonArray{item->data(Qt::UserRole).toJsonObject()}}},
                {}, false) : QString{});
        });
        QObject::connect(this->selection_, &QPushButton::clicked, this, [this] {
            this->setAllChecked(this->checkedTabs().isEmpty());
        });
        QObject::connect(cancel, &QPushButton::clicked, this,
                         &QDialog::reject);
        QObject::connect(this->open_, &QPushButton::clicked, this,
                         [this] { this->openSelectedTabs(); });
        this->resize(515, 470);
    }

private:
    void browse(QFileDialog::FileMode mode)
    {
        const auto start = QStandardPaths::writableLocation(
            QStandardPaths::GenericDataLocation);
        auto *picker = new QFileDialog(
            this, mode == QFileDialog::Directory ? u"Choose a profile folder"_s
                                                  : u"Choose a saved chat layout"_s,
            start);
        picker->setObjectName(u"forkChatSourcePicker"_s);
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setWindowModality(Qt::WindowModal);
        picker->setFileMode(mode);
        if (mode == QFileDialog::Directory)
        {
            picker->setOption(QFileDialog::ShowDirsOnly);
        }
        else
        {
            picker->setNameFilter(u"Chat layouts (*.json)"_s);
        }
        QObject::connect(picker, &QFileDialog::accepted, this, [this, picker] {
            const auto selected = picker->selectedFiles().value(0);
            if (!selected.isEmpty())
            {
                this->path_->setText(selected);
                this->loadPreview();
            }
        });
        picker->show();
    }

    void clearPreview()
    {
        this->tabs_->clear();
        this->preview_->clear();
        this->sourceStatus_->hide();
        this->updateSelection();
    }

    void loadPreview()
    {
        this->clearPreview();
        const auto imported = readForkChatTabs(this->path_->text());
        if (!imported)
        {
            this->sourceStatus_->setText(imported.error());
            this->sourceStatus_->show();
            return;
        }

        {
            const QSignalBlocker blocked(this->tabs_);
            for (const auto &window : imported->windows)
            {
                for (const auto &value : window.tabs)
                {
                    auto tab = value.toObject();
                    const auto title = importedTabTitle(tab);
                    tab.insert("previewTitle"_L1, title);
                    const auto text = u"%1 · %2"_s.arg(window.label, title);
                    auto *item = new QListWidgetItem(text, this->tabs_);
                    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled |
                                   Qt::ItemIsUserCheckable);
                    item->setToolTip(text.toHtmlEscaped());
                    item->setData(Qt::UserRole, tab);
                    item->setCheckState(Qt::Checked);
                }
            }
        }
        QStringList notices{
            u"Found %1 compatible chat tabs."_s.arg(this->tabs_->count())};
        if (imported->skippedTabs > 0)
        {
            notices.append(imported->skippedTabs == 1
                               ? u"Skipped one empty or unsupported tab."_s
                               : u"Skipped %1 empty or unsupported tabs."_s.arg(imported->skippedTabs));
        }
        if (imported->skippedPanes)
        {
            notices.append(u"Some panes in the listed tabs were skipped."_s);
        }
        this->sourceStatus_->setText(notices.join(u' '));
        this->sourceStatus_->show();
        this->tabs_->setCurrentRow(0);
        this->updateSelection();
    }

    void setAllChecked(bool checked)
    {
        {
            const QSignalBlocker blocked(this->tabs_);
            for (int i = 0; i < this->tabs_->count(); ++i)
            {
                this->tabs_->item(i)->setCheckState(checked ? Qt::Checked
                                                           : Qt::Unchecked);
            }
        }
        this->updateSelection();
    }

    QJsonArray checkedTabs() const
    {
        QJsonArray selected;
        for (int i = 0; i < this->tabs_->count(); ++i)
        {
            const auto *item = this->tabs_->item(i);
            if (item->checkState() == Qt::Checked)
            {
                selected.append(item->data(Qt::UserRole).toJsonObject());
            }
        }
        return selected;
    }

    void updateSelection()
    {
        auto selected = this->checkedTabs();
        this->selection_->setEnabled(this->tabs_->count() > 0);
        this->selection_->setText(selected.isEmpty() ? u"Select all"_s
                                                     : u"Clear selection"_s);
        const auto layout = forkChatSelection(std::move(selected));
        this->layout_ = layout ? *layout : QJsonObject{};
        this->open_->setEnabled(layout.has_value());
        this->selectionStatus_->setText(layout ? QString{} : layout.error());
        this->selectionStatus_->setVisible(!layout && this->tabs_->count() > 0);
    }

    void openSelectedTabs()
    {
        if (!this->window_ || this->layout_.isEmpty())
        {
            return;
        }
        auto &opened = getApp()->getWindows()->openWorkspaceScene(
            decodeLayout(this->layout_), {});
        opened.resize(this->window_->size());
        this->accept();
        activate(opened);
    }

    QPointer<Window> window_;
    QLineEdit *path_{};
    QListWidget *tabs_{};
    QPlainTextEdit *preview_{};
    QLabel *sourceStatus_{};
    QLabel *selectionStatus_{};
    QPushButton *selection_{};
    QPushButton *open_{};
    QJsonObject layout_;
};

}  // namespace

void showForkChatImport(Window *window, QDialog *parent)
{
    auto *dialog = new ForkChatImportDialog(window, parent);
    QObject::connect(dialog, &QDialog::accepted, parent, &QDialog::accept);
    dialog->show();
}

namespace {

QString updateSnapshotPath()
{
    return QFileInfo(filePath()).dir().filePath(u"workspace-before-update.json"_s);
}

QJsonObject readUpdateSnapshot()
{
    const QFileInfo info(updateSnapshotPath());
    QFile file(info.absoluteFilePath());
    if (!info.isFile() || info.isSymLink() || !file.open(QIODevice::ReadOnly) ||
        file.size() > MAX_FILE_BYTES)
    {
        return {};
    }
    const auto data = file.read(MAX_FILE_BYTES + 1);
    if (data.size() > MAX_FILE_BYTES)
    {
        return {};
    }
    const auto layout = QJsonDocument::fromJson(data).object();
    return validLayout(layout) ? layout : QJsonObject{};
}

}  // namespace

bool saveWorkspaceBeforeUpdate()
{
    auto *app = dynamic_cast<Application *>(tryGetApp());
    if (!app || !getSettings()->isSaveEnabled())
    {
        return false;
    }
    const auto layout = captureLayout(app->getWindows()->getMainWindow());
    if (!validLayout(layout))
    {
        return false;
    }
    const auto data = QJsonDocument(layout).toJson(QJsonDocument::Compact);
    if (data.size() > MAX_FILE_BYTES)
    {
        return false;
    }
    const auto path = updateSnapshotPath();
    if (QFileInfo(path).isSymLink())
    {
        return false;
    }
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
           file.write(data) == data.size() && file.commit();
}

bool hasWorkspaceBeforeUpdate()
{
    return !readUpdateSnapshot().isEmpty();
}

void openWorkspaceBeforeUpdate(Window *window)
{
    const auto layout = readUpdateSnapshot();
    if (!window || layout.isEmpty())
    {
        QMessageBox::information(window, u"Workspace snapshot"_s,
                                 u"No saved workspace from before the update is available."_s);
        return;
    }
    const auto tabs = layout.value("tabs"_L1).toArray();
    auto &opened = getApp()->getWindows()->openWorkspaceScene(
        decodeLayout(layout), [&tabs](SplitContainer &tab, size_t index) {
            restoreSplitAppearance(tab, tabs[index].toObject());
        });
    opened.resize(window->size());
    activate(opened);
}

Window *openWorkspaceLayout(Window *window, const QJsonObject &layout)
{
    if (!window || !validLayout(layout))
    {
        return nullptr;
    }
    const auto tabs = layout.value("tabs"_L1).toArray();
    auto &opened = getApp()->getWindows()->openWorkspaceScene(
        decodeLayout(layout), [&tabs](SplitContainer &tab, size_t index) {
            restoreSplitAppearance(tab, tabs[index].toObject());
        });
    opened.resize(window->size());
    activate(opened);
    return &opened;
}

QByteArray workspaceLayoutFingerprint(Window *window)
{
    return window ? QJsonDocument(layoutFingerprint(captureLayout(*window))).toJson(QJsonDocument::Compact)
                  : QByteArray{};
}

bool canCloseWorkspaceLayout(Window *window, const QByteArray &fingerprint)
{
    return window && unsavedWork(*window).isEmpty() &&
           workspaceLayoutFingerprint(window) == fingerprint;
}

void undoWorkspaceScene(Window *window)
{
    auto &transition = lastTransition();
    if (!transition.applied || !transition.previous)
    {
        QMessageBox::information(
            window, u"Workspace Scenes"_s,
            u"There is no open workspace switch to undo."_s);
        return;
    }

    // Always preserve edits, drafts and active recordings in the scene window.
    const auto pending = unsavedWork(*transition.applied);
    if (!pending.isEmpty() ||
        transition.initialLayout !=
            layoutFingerprint(captureLayout(*transition.applied)))
    {
        const auto reason = pending.isEmpty() ? u"layout changes"_s : pending;
        QMessageBox::information(
            window, u"Workspace kept open"_s,
            u"The scene has %1. You can keep it open and return to your "
            "previous window."_s.arg(reason));
        activate(*transition.previous);
        return;
    }

    const auto previous = transition.previous;
    const auto applied = transition.applied;
    transition = {};
    applied->close();
    activate(*previous);
}

}  // namespace chatterino
