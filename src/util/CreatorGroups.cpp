// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/CreatorGroups.hpp"

#include "providers/tiktok/TikTokTypes.hpp"
#include "providers/youtube/YouTubeApi.hpp"
#include "util/Expected.hpp"
#include "util/Twitch.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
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
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>
#include <vector>

namespace chatterino {

QString openChannelPlatformLabel(OpenChannelPlatform platform)
{
    switch (platform)
    {
        case OpenChannelPlatform::Twitch:
            return QStringLiteral("Twitch");
        case OpenChannelPlatform::Kick:
            return QStringLiteral("Kick");
        case OpenChannelPlatform::YouTube:
            return QStringLiteral("YouTube");
        case OpenChannelPlatform::TikTok:
            return QStringLiteral("TikTok");
    }
    return {};
}

std::optional<OpenChannelTarget> normalizeNamedChannelTarget(
    OpenChannelPlatform platform, QString source)
{
    source = source.trimmed();
    if (source.isEmpty() || source.size() > 512)
    {
        return std::nullopt;
    }

    switch (platform)
    {
        case OpenChannelPlatform::Twitch: {
            source = cleanChannelName(source);
            static const QRegularExpression name(
                QStringLiteral("\\A[a-z0-9_]{1,25}\\z"));
            if (!name.match(source).hasMatch())
            {
                return std::nullopt;
            }
            break;
        }
        case OpenChannelPlatform::Kick: {
            source = source.toLower();
            if (source.startsWith(u":kick:"))
            {
                source.remove(0, 6);
            }
            static const QRegularExpression name(
                QStringLiteral("\\A[a-z0-9_-]{1,64}\\z"));
            if (!name.match(source).hasMatch())
            {
                return std::nullopt;
            }
            break;
        }
        case OpenChannelPlatform::YouTube:
            if (!YouTubeApi::isValidSource(source))
            {
                return std::nullopt;
            }
            source = YouTubeApi::normalizeSource(source);
            break;
        case OpenChannelPlatform::TikTok: {
            auto handle = normalizeTikTokHandle(source);
            if (!handle)
            {
                return std::nullopt;
            }
            source = std::move(*handle);
            break;
        }
    }
    return OpenChannelTarget{platform, std::move(source)};
}

bool CreatorGroupLink::operator==(const CreatorGroupLink &other) const
{
    return this->target.platform == other.target.platform &&
           this->target.source == other.target.source &&
           this->anonymous == other.anonymous;
}

QString CreatorGroupLink::label() const
{
    auto source = this->target.source;
    if (this->target.platform == OpenChannelPlatform::YouTube &&
        source.startsWith(u"handle:"))
    {
        source.remove(0, 7);
        if (!source.startsWith(u'@'))
        {
            source.prepend(u'@');
        }
    }
    return QStringLiteral("%1 · %2%3")
        .arg(openChannelPlatformLabel(this->target.platform), source,
             this->anonymous ? QStringLiteral(" (read only)") : QString{});
}

namespace {

constexpr size_t MAX_GROUPS = 48;
constexpr size_t MAX_LINKS_PER_GROUP = 8;
constexpr qsizetype MAX_GROUP_NAME = 80;
constexpr qint64 MAX_STORE_BYTES = 384 * 1024;

using Group = CreatorGroup;
using Groups = std::vector<CreatorGroup>;

std::optional<OpenChannelPlatform> parsePlatform(const QString &name)
{
    const auto platform =
        std::ranges::find_if(OPEN_CHANNEL_PLATFORMS, [&](auto p) {
            return name == openChannelPlatformLabel(p);
        });
    return platform == OPEN_CHANNEL_PLATFORMS.end() ? std::nullopt
                                                    : std::optional{*platform};
}

ExpectedStr<Groups> readGroups(const QString &path)
{
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            QStringLiteral("Creator Groups requires a regular profile file."));
    }
    if (!info.exists())
    {
        return Groups{};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_STORE_BYTES)
    {
        return makeUnexpected(QStringLiteral("Couldn’t read Creator Groups."));
    }
    const auto bytes = file.read(MAX_STORE_BYTES + 1);
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto groups = root.value(QStringLiteral("groups"));
    const auto invalid = [] {
        return makeUnexpected(QStringLiteral(
            "Creator Groups contains invalid data. The file was kept."));
    };
    if (bytes.size() > MAX_STORE_BYTES ||
        file.error() != QFileDevice::NoError ||
        root.value(QStringLiteral("version")).toInt() != 1 ||
        !groups.isArray() || groups.toArray().size() > MAX_GROUPS)
    {
        return invalid();
    }

    Groups result;
    for (const auto groupValue : groups.toArray())
    {
        const auto object = groupValue.toObject();
        auto name = object.value(QStringLiteral("name")).toString().trimmed();
        const auto channels = object.value(QStringLiteral("channels"));
        if (name.isEmpty() || name.size() > MAX_GROUP_NAME ||
            !channels.isArray() ||
            channels.toArray().size() > MAX_LINKS_PER_GROUP ||
            std::ranges::any_of(result, [&](const auto &group) {
                return group.name.compare(name, Qt::CaseInsensitive) == 0;
            }))
        {
            return invalid();
        }

        Group group{.name = std::move(name)};
        for (const auto channelValue : channels.toArray())
        {
            const auto channel = channelValue.toObject();
            const auto platform = parsePlatform(
                channel.value(QStringLiteral("platform")).toString());
            const auto target =
                platform
                    ? normalizeNamedChannelTarget(
                          *platform,
                          channel.value(QStringLiteral("source")).toString())
                    : std::nullopt;
            const auto anonymous = channel.value(QStringLiteral("anonymous"));
            if (!target || !anonymous.isBool() ||
                (target->platform != OpenChannelPlatform::Twitch &&
                 anonymous.toBool()))
            {
                return invalid();
            }
            const CreatorGroupLink link{*target, anonymous.toBool()};
            if (std::ranges::find(group.channels, link) != group.channels.end())
            {
                return invalid();
            }
            group.channels.push_back(link);
        }
        result.push_back(std::move(group));
    }
    return result;
}

ExpectedStr<void> writeGroups(const QString &path, const Groups &before,
                              const Groups &after)
{
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return makeUnexpected(
            QStringLiteral("Creator Groups is busy or unwritable. Try again."));
    }
    const auto current = readGroups(path);
    if (!current)
    {
        return makeUnexpected(current.error());
    }
    if (*current != before)
    {
        return makeUnexpected(
            QStringLiteral("Groups changed in another window. Reopen Creator "
                           "Groups to reload them."));
    }

    QJsonArray groups;
    for (const auto &group : after)
    {
        QJsonArray channels;
        for (const auto &link : group.channels)
        {
            channels.append(QJsonObject{
                {QStringLiteral("platform"),
                 openChannelPlatformLabel(link.target.platform)},
                {QStringLiteral("source"), link.target.source},
                {QStringLiteral("anonymous"), link.anonymous},
            });
        }
        groups.append(QJsonObject{{QStringLiteral("name"), group.name},
                                  {QStringLiteral("channels"), channels}});
    }
    const auto bytes = QJsonDocument(QJsonObject{
                                         {QStringLiteral("version"), 1},
                                         {QStringLiteral("groups"), groups},
                                     })
                           .toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (bytes.size() > MAX_STORE_BYTES || !file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(QStringLiteral("Couldn’t save Creator Groups."));
    }
    return {};
}

std::optional<CreatorGroupLink> editChannel(
    QWidget *parent, const std::optional<CreatorGroupLink> &initial)
{
    const QPointer dialog(new QDialog(parent));
    dialog->setWindowTitle(QStringLiteral("Creator channel"));
    auto *layout = new QVBoxLayout(dialog);
    auto *form = new QFormLayout;
    auto *platform = new QComboBox(dialog);
    platform->setAccessibleName(QStringLiteral("Channel platform"));
    for (const auto p : OPEN_CHANNEL_PLATFORMS)
    {
        platform->addItem(openChannelPlatformLabel(p), static_cast<int>(p));
    }
    auto *source = new QLineEdit(dialog);
    source->setAccessibleName(QStringLiteral("Channel name or link"));
    source->setPlaceholderText(QStringLiteral("Channel name, handle, or link"));
    source->setMaxLength(4096);
    auto *anonymous = new QCheckBox(
        QStringLiteral("Join Twitch anonymously (read only)"), dialog);
    form->addRow(QStringLiteral("Platform"), platform);
    form->addRow(QStringLiteral("Channel"), source);
    form->addRow(QString{}, anonymous);
    layout->addLayout(form);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);

    if (initial)
    {
        platform->setCurrentIndex(
            platform->findData(static_cast<int>(initial->target.platform)));
        source->setText(initial->target.source);
        anonymous->setChecked(initial->anonymous);
    }
    const auto selectedPlatform = [platform] {
        return static_cast<OpenChannelPlatform>(
            platform->currentData().toInt());
    };
    const auto refresh = [=] {
        const auto linked = parseOpenChannelLink(source->text());
        const bool isTwitch =
            (linked ? linked->platform : selectedPlatform()) ==
            OpenChannelPlatform::Twitch;
        anonymous->setEnabled(isTwitch);
        status->setText(
            linked ? QStringLiteral("Detected a %1 link.")
                         .arg(openChannelPlatformLabel(linked->platform))
                   : QString{});
    };
    QObject::connect(platform, &QComboBox::currentIndexChanged, dialog.data(),
                     refresh);
    QObject::connect(source, &QLineEdit::textChanged, dialog.data(), refresh);
    refresh();

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
    layout->addWidget(buttons);
    std::optional<CreatorGroupLink> result;
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog.data(), [&] {
        auto target = parseOpenChannelLink(source->text());
        if (target)
        {
            target =
                normalizeNamedChannelTarget(target->platform, target->source);
        }
        else
        {
            target =
                normalizeNamedChannelTarget(selectedPlatform(), source->text());
        }
        if (!target)
        {
            status->setText(QStringLiteral(
                "Enter a supported channel name, handle, or link."));
            source->setFocus();
            return;
        }
        const bool readOnly = target->platform == OpenChannelPlatform::Twitch &&
                              anonymous->isChecked();
        result = CreatorGroupLink{std::move(*target), readOnly};
        dialog->accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog.data(),
                     &QDialog::reject);
    source->setFocus();
    source->selectAll();
    dialog->exec();
    delete dialog.data();
    return result;
}

class CreatorGroupsDialog final : public QDialog
{
public:
    CreatorGroupsDialog(QWidget *parent, QString path,
                        std::optional<CreatorGroupLink> current, bool canSave,
                        bool manageOnly = false)
        : QDialog(parent)
        , path_(std::move(path))
        , current_(std::move(current))
        , canSave_(canSave)
    {
        this->setWindowTitle(QStringLiteral("Creator Groups"));
        this->resize(660, 440);
        auto *layout = new QVBoxLayout(this);
        auto *description = new QLabel(
            manageOnly ? QStringLiteral("Group the channels you watch together.")
                       : QStringLiteral("Group the channels you watch. Choose a "
                                        "channel to fill the picker."),
            this);
        description->setWordWrap(true);
        layout->addWidget(description);

        this->query_ = new QLineEdit(this);
        this->query_->setAccessibleName(
            QStringLiteral("Search creator groups"));
        this->query_->setPlaceholderText(
            QStringLiteral("Search creators or channels"));
        this->query_->setClearButtonEnabled(true);
        layout->addWidget(this->query_);

        auto *split = new QSplitter(Qt::Horizontal, this);
        split->setChildrenCollapsible(false);
        this->groupList_ = new QListWidget(split);
        this->groupList_->setAccessibleName(QStringLiteral("Creator groups"));
        this->channelList_ = new QListWidget(split);
        this->channelList_->setAccessibleName(
            QStringLiteral("Channels in group"));
        split->setStretchFactor(1, 2);
        layout->addWidget(split, 1);

        auto *groupActions = new QHBoxLayout;
        this->addGroup_ = new QPushButton(QStringLiteral("New group…"), this);
        this->rename_ = new QPushButton(QStringLiteral("Rename group…"), this);
        this->removeGroup_ =
            new QPushButton(QStringLiteral("Remove group…"), this);
        groupActions->addWidget(this->addGroup_);
        groupActions->addWidget(this->rename_);
        groupActions->addWidget(this->removeGroup_);
        groupActions->addStretch();
        layout->addLayout(groupActions);

        auto *channelActions = new QHBoxLayout;
        this->addChannel_ =
            new QPushButton(QStringLiteral("Add channel…"), this);
        this->addCurrent_ =
            new QPushButton(QStringLiteral("Add picker channel"), this);
        this->editChannel_ =
            new QPushButton(QStringLiteral("Edit channel…"), this);
        this->removeChannel_ =
            new QPushButton(QStringLiteral("Remove channel"), this);
        channelActions->addWidget(this->addChannel_);
        channelActions->addWidget(this->addCurrent_);
        channelActions->addWidget(this->editChannel_);
        channelActions->addWidget(this->removeChannel_);
        channelActions->addStretch();
        layout->addLayout(channelActions);

        this->status_ = new QLabel(this);
        this->status_->setTextFormat(Qt::PlainText);
        this->status_->setWordWrap(true);
        layout->addWidget(this->status_);
        auto *buttons = new QDialogButtonBox(
            manageOnly ? QDialogButtonBox::Close : QDialogButtonBox::Cancel, this);
        this->use_ = buttons->addButton(QStringLiteral("Use channel"),
                                        QDialogButtonBox::AcceptRole);
        this->use_->setVisible(!manageOnly);
        this->use_->setAutoDefault(!manageOnly);
        layout->addWidget(buttons);

        QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                         &QDialog::reject);
        QObject::connect(buttons, &QDialogButtonBox::accepted, this, [this] {
            this->useChannel();
        });
        QObject::connect(this->query_, &QLineEdit::textChanged, this, [this] {
            this->refreshGroups(this->groupIndex());
        });
        QObject::connect(this->groupList_, &QListWidget::currentRowChanged,
                         this, [this] {
                             this->refreshChannels();
                         });
        QObject::connect(this->channelList_, &QListWidget::currentRowChanged,
                         this, [this] {
                             this->updateButtons();
                         });
        if (!manageOnly)
        {
            QObject::connect(this->channelList_, &QListWidget::itemDoubleClicked,
                             this, [this] {
                                 this->useChannel();
                             });
        }
        QObject::connect(this->addGroup_, &QPushButton::clicked, this, [this] {
            this->renameGroup(true);
        });
        QObject::connect(this->rename_, &QPushButton::clicked, this, [this] {
            this->renameGroup(false);
        });
        QObject::connect(this->removeGroup_, &QPushButton::clicked, this,
                         [this] {
                             this->removeGroup();
                         });
        QObject::connect(this->addChannel_, &QPushButton::clicked, this,
                         [this] {
                             this->changeChannel(false);
                         });
        QObject::connect(this->addCurrent_, &QPushButton::clicked, this,
                         [this] {
                             if (this->current_)
                             {
                                 this->saveChannel(*this->current_, -1);
                             }
                         });
        QObject::connect(this->editChannel_, &QPushButton::clicked, this,
                         [this] {
                             this->changeChannel(true);
                         });
        QObject::connect(this->removeChannel_, &QPushButton::clicked, this,
                         [this] {
                             this->removeChannel();
                         });

        const auto read = readGroups(this->path_);
        if (read)
        {
            this->groups_ = *read;
        }
        else
        {
            this->status_->setText(read.error());
            this->canSave_ = false;
        }
        this->refreshGroups(0);
        this->query_->setFocus();
    }

    std::optional<CreatorGroupLink> selected_;

private:
    int groupIndex() const
    {
        const auto *item = this->groupList_->currentItem();
        return item ? item->data(Qt::UserRole).toInt() : -1;
    }

    bool matches(const Group &group) const
    {
        const auto terms =
            this->query_->text().simplified().split(u' ', Qt::SkipEmptyParts);
        return std::ranges::all_of(terms, [&](const auto &term) {
            return group.name.contains(term, Qt::CaseInsensitive) ||
                   std::ranges::any_of(group.channels,
                                       [&](const auto &channel) {
                                           return channel.label().contains(
                                               term, Qt::CaseInsensitive);
                                       });
        });
    }

    void refreshGroups(int selected)
    {
        const QSignalBlocker blocked(this->groupList_);
        this->groupList_->clear();
        for (int index = 0; index < std::ssize(this->groups_); ++index)
        {
            const auto &group = this->groups_[index];
            if (!this->matches(group))
            {
                continue;
            }
            auto *item = new QListWidgetItem(group.name, this->groupList_);
            item->setData(Qt::UserRole, index);
            if (index == selected)
            {
                this->groupList_->setCurrentItem(item);
            }
        }
        if (!this->groupList_->currentItem() && this->groupList_->count() > 0)
        {
            this->groupList_->setCurrentRow(0);
        }
        this->refreshChannels();
        if (this->canSave_)
        {
            this->status_->setText(
                this->groupList_->count() == 0
                    ? (this->groups_.empty()
                           ? QStringLiteral(
                                 "Create a group to start linking channels.")
                           : QStringLiteral("No groups match this search."))
                    : QString{});
        }
    }

    void refreshChannels(int selected = 0)
    {
        const QSignalBlocker blocked(this->channelList_);
        const int group = this->groupIndex();
        this->channelList_->clear();
        if (group >= 0)
        {
            for (const auto &channel : this->groups_[group].channels)
            {
                this->channelList_->addItem(channel.label());
            }
        }
        if (this->channelList_->count() > 0)
        {
            this->channelList_->setCurrentRow(
                std::min(selected, this->channelList_->count() - 1));
        }
        this->updateButtons();
    }

    void updateButtons()
    {
        const int group = this->groupIndex();
        const bool hasGroup = group >= 0;
        const bool hasLink = this->channelList_->currentRow() >= 0;
        const bool room = hasGroup && this->groups_[group].channels.size() <
                                          MAX_LINKS_PER_GROUP;
        this->addGroup_->setEnabled(this->canSave_ &&
                                    this->groups_.size() < MAX_GROUPS);
        this->rename_->setEnabled(this->canSave_ && hasGroup);
        this->removeGroup_->setEnabled(this->canSave_ && hasGroup);
        this->addChannel_->setEnabled(this->canSave_ && room);
        this->addCurrent_->setVisible(this->current_.has_value());
        this->addCurrent_->setEnabled(this->canSave_ && room);
        this->editChannel_->setEnabled(this->canSave_ && hasLink);
        this->removeChannel_->setEnabled(this->canSave_ && hasLink);
        this->use_->setEnabled(hasLink);
    }

    void useChannel()
    {
        const int group = this->groupIndex();
        const int row = this->channelList_->currentRow();
        if (this->use_->isVisible() && group >= 0 && row >= 0)
        {
            this->selected_ = this->groups_[group].channels[row];
            this->accept();
        }
    }

    bool save(Groups next, int selected, bool clearSearch = false)
    {
        if (!this->canSave_)
        {
            return false;
        }
        const auto saved = writeGroups(this->path_, this->groups_, next);
        if (!saved)
        {
            this->status_->setText(saved.error());
            return false;
        }
        this->groups_ = std::move(next);
        if (clearSearch)
        {
            const QSignalBlocker blocked(this->query_);
            this->query_->clear();
        }
        this->refreshGroups(selected);
        return true;
    }

    void renameGroup(bool create)
    {
        const int index = this->groupIndex();
        if (!create && index < 0)
        {
            return;
        }
        const QPointer self(this);
        bool accepted = false;
        const auto name =
            QInputDialog::getText(
                this,
                create ? QStringLiteral("New creator group")
                       : QStringLiteral("Rename creator group"),
                QStringLiteral("Group name"), QLineEdit::Normal,
                create ? QString{} : this->groups_[index].name, &accepted)
                .trimmed();
        if (!self || !accepted)
        {
            return;
        }
        if (name.isEmpty() || name.size() > MAX_GROUP_NAME)
        {
            this->status_->setText(
                QStringLiteral("Use a name between 1 and 80 characters."));
            return;
        }
        for (int i = 0; i < std::ssize(this->groups_); ++i)
        {
            if ((create || i != index) &&
                this->groups_[i].name.compare(name, Qt::CaseInsensitive) == 0)
            {
                this->status_->setText(
                    QStringLiteral("A group with that name already exists."));
                return;
            }
        }
        auto next = this->groups_;
        if (create)
        {
            next.push_back(Group{.name = name});
            this->save(std::move(next), static_cast<int>(this->groups_.size()),
                       true);
        }
        else
        {
            next[index].name = name;
            this->save(std::move(next), index, true);
        }
    }

    void removeGroup()
    {
        const int group = this->groupIndex();
        if (group < 0)
        {
            return;
        }
        auto *confirmation = new QMessageBox(
            QMessageBox::Question, QStringLiteral("Remove creator group"),
            QStringLiteral("Remove this group and its saved channel links?"),
            QMessageBox::Yes | QMessageBox::No, this);
        confirmation->setDefaultButton(QMessageBox::No);
        confirmation->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(confirmation, &QDialog::finished, this,
                         [this, group](int result) {
                             if (result == QMessageBox::Yes)
                             {
                                 auto next = this->groups_;
                                 next.erase(next.begin() + group);
                                 this->save(std::move(next), group);
                             }
                         });
        confirmation->open();
    }

    void changeChannel(bool editing)
    {
        const int group = this->groupIndex();
        const int row = editing ? this->channelList_->currentRow() : -1;
        if (group < 0 || (editing && row < 0))
        {
            return;
        }
        const QPointer self(this);
        if (const auto chosen = editChannel(
                this, editing
                          ? std::optional{this->groups_[group].channels[row]}
                          : std::nullopt); self && chosen)
        {
            this->saveChannel(*chosen, row);
        }
    }

    void saveChannel(const CreatorGroupLink &channel, int row)
    {
        const int group = this->groupIndex();
        if (group < 0)
        {
            return;
        }
        auto next = this->groups_;
        auto &channels = next[group].channels;
        const auto same = std::ranges::find(channels, channel);
        if (same != channels.end() && same - channels.begin() != row)
        {
            this->status_->setText(
                QStringLiteral("This channel and read-only preference are "
                               "already in the group."));
            return;
        }
        if (row >= 0)
        {
            channels[row] = channel;
        }
        else if (channels.size() < MAX_LINKS_PER_GROUP)
        {
            row = static_cast<int>(channels.size());
            channels.push_back(channel);
        }
        else
        {
            return;
        }
        if (this->save(std::move(next), group, true))
        {
            this->refreshChannels(row);
        }
    }

    void removeChannel()
    {
        const int group = this->groupIndex();
        const int row = this->channelList_->currentRow();
        if (group >= 0 && row >= 0)
        {
            auto next = this->groups_;
            auto &channels = next[group].channels;
            channels.erase(channels.begin() + row);
            this->save(std::move(next), group, true);
        }
    }

    const QString path_;
    const std::optional<CreatorGroupLink> current_;
    Groups groups_;
    bool canSave_;
    QLineEdit *query_{};
    QListWidget *groupList_{};
    QListWidget *channelList_{};
    QLabel *status_{};
    QPushButton *addGroup_{};
    QPushButton *rename_{};
    QPushButton *removeGroup_{};
    QPushButton *addChannel_{};
    QPushButton *addCurrent_{};
    QPushButton *editChannel_{};
    QPushButton *removeChannel_{};
    QPushButton *use_{};
};

}  // namespace

ExpectedStr<std::vector<CreatorGroup>> loadCreatorGroups(
    const QString &profileDirectory)
{
    const QFileInfo folder(profileDirectory);
    if (!folder.isDir() || folder.isSymLink())
    {
        return makeUnexpected(
            QStringLiteral("The MuggyRino profile folder is unavailable."));
    }
    return readGroups(
        QDir(profileDirectory).filePath(QStringLiteral("creator-groups.json")));
}

ExpectedStr<void> manageCreatorGroups(QWidget *parent,
                                      const QString &profileDirectory,
                                      bool canSave,
                                      std::function<void()> afterClose)
{
    const QFileInfo folder(profileDirectory);
    if (!folder.isDir() || folder.isSymLink())
    {
        return makeUnexpected(
            QStringLiteral("The MuggyRino profile folder is unavailable."));
    }
    auto *dialog = new CreatorGroupsDialog(
        parent,
        QDir(profileDirectory).filePath(QStringLiteral("creator-groups.json")),
        std::nullopt, canSave, true);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    QObject::connect(dialog, &QDialog::finished, parent ? parent : dialog,
                     [afterClose = std::move(afterClose)] {
                         if (afterClose)
                         {
                             afterClose();
                         }
                     });
    dialog->open();
    return {};
}

std::optional<CreatorGroupLink> chooseCreatorGroupChannel(
    QWidget *parent, const QString &profileDirectory,
    const std::optional<CreatorGroupLink> &current, bool canSave)
{
    const QFileInfo folder(profileDirectory);
    if (!folder.isDir() || folder.isSymLink())
    {
        auto *warning = new QMessageBox(
            QMessageBox::Warning, QStringLiteral("Creator Groups"),
            QStringLiteral("The MuggyRino profile folder is unavailable."),
            QMessageBox::Ok, parent);
        warning->setAttribute(Qt::WA_DeleteOnClose);
        warning->open();
        return {};
    }
    const QPointer dialog(new CreatorGroupsDialog(
        parent,
        QDir(profileDirectory).filePath(QStringLiteral("creator-groups.json")),
        current, canSave));
    const auto accepted = dialog->exec() == QDialog::Accepted;
    auto selected = dialog && accepted ? std::move(dialog->selected_)
                                       : std::nullopt;
    delete dialog.data();
    return selected;
}

}  // namespace chatterino
