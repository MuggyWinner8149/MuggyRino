// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/ChatTriageTools.hpp"
#include "widgets/dialogs/CrossChatTools.hpp"
#include "util/ChatterLabels.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/Message.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/tiktok/TikTokAccount.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/youtube/YouTubeAccount.hpp"
#include "providers/youtube/YouTubeChannel.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/CreatorGroups.hpp"
#include "util/MultiChannel.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/Window.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/layout/FlowLayout.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPixmap>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTimeZone>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace chatterino {
namespace {

constexpr size_t MAX_INBOX_ENTRIES = 300;
constexpr size_t MAX_CATCH_UP_ENTRIES = 200;
constexpr size_t MAX_INBOX_RULES = 40;
constexpr qint64 MAX_RULE_BYTES = 160 * 1024;
constexpr qint64 MAX_INBOX_BYTES = 24 * 1024 * 1024;
constexpr int MAX_FIELD_CHARS = 300;

enum Event : int {
    All = 0,
    Mention = 1,
    Reply = 2,
    Highlight = 4,
};

QString eventName(int event)
{
    switch (event)
    {
        case Mention:
            return QStringLiteral("Mentions of me");
        case Reply:
            return QStringLiteral("Thread replies");
        case Highlight:
            return QStringLiteral("Highlights");
        default:
            return QStringLiteral("Any public message");
    }
}

QString eventLabels(int events)
{
    QStringList labels;
    for (const auto event : {Mention, Reply, Highlight})
    {
        if ((events & event) != 0)
        {
            labels.append(eventName(event));
        }
    }
    return labels.join(QStringLiteral(", "));
}

QString accountUsername(MessagePlatform platform)
{
    auto *accounts = getApp()->getAccounts();
    switch (platform)
    {
        case MessagePlatform::AnyOrTwitch: {
            const auto current = accounts->twitch.getCurrent();
            return current->isAnon() ? QString{} : current->getUserName();
        }
        case MessagePlatform::Kick: {
            const auto current = accounts->kick.current();
            return current->isAnonymous() ? QString{} : current->username();
        }
        case MessagePlatform::YouTube: {
            const auto current = accounts->youtube.current();
            return current->isAnonymous() ? QString{} : current->handle();
        }
        case MessagePlatform::TikTok: {
            const auto current = accounts->tiktok.current();
            return current->isAnonymous() ? QString{} : current->handle();
        }
    }
    return {};
}

bool mentionsAccount(QStringView text, QString username)
{
    if (username.isEmpty())
    {
        return false;
    }
    if (!username.startsWith(u'@'))
    {
        username.prepend(u'@');
    }
    const auto isUsernameChar = [](QChar chara) {
        return chara.isLetterOrNumber() || chara == u'_' || chara == u'@';
    };
    auto from = qsizetype(0);
    while ((from = text.indexOf(username, from, Qt::CaseInsensitive)) >= 0)
    {
        const auto end = from + username.size();
        if ((from == 0 || !isUsernameChar(text[from - 1])) &&
            (end == text.size() || !isUsernameChar(text[end])))
        {
            return true;
        }
        from = end;
    }
    return false;
}

int classify(const Message &message, MessageFlags flags, bool checkMention)
{
    int events = 0;
    if (flags.has(MessageFlag::Highlighted))
    {
        events |= Highlight;
    }
    if (flags.has(MessageFlag::ReplyMessage) || message.replyParent != nullptr)
    {
        events |= Reply;
    }
    if (checkMention &&
        mentionsAccount(message.messageText, accountUsername(message.platform)))
    {
        events |= Mention;
    }
    return events;
}

bool canCapture(const Message &message, MessageFlags flags,
                bool includeBackfill = false)
{
    constexpr MessageFlags excluded{
        MessageFlag::Whisper,
        MessageFlag::DoNotLog,
        MessageFlag::System,
        MessageFlag::Disabled,
        MessageFlag::RestrictedMessage,
        MessageFlag::AutoMod,
        MessageFlag::InvalidReplyTarget,
        MessageFlag::ModerationAction,
    };
    return message.translatedFrom == nullptr && !flags.hasAny(excluded) &&
           !message.flags.hasAny(excluded) &&
           (includeBackfill || (!flags.has(MessageFlag::RecentMessage) &&
                                !message.flags.has(MessageFlag::RecentMessage)));
}

struct Entry {
    SavedMessage message;
    QString reason;
    std::weak_ptr<const Message> liveMessage;
    QPointer<Split> split;
    bool unread = true;
    QColor accent;
};

bool sameMessage(const Entry &entry, const SavedMessage &message,
                 const MessagePtr &live)
{
    if (const auto current = entry.liveMessage.lock();
        current && current == live)
    {
        return true;
    }
    if (entry.message.platform != message.platform ||
        entry.message.channel != message.channel)
    {
        return false;
    }
    if (!message.messageId.isEmpty())
    {
        return entry.message.messageId == message.messageId;
    }
    return message.sentAt.isValid() && message.sentAt == entry.message.sentAt &&
           message.author == entry.message.author &&
           message.text == entry.message.text;
}

QString rowText(const Entry &entry)
{
    return QStringLiteral("%1  ·  %2  ·  %3")
        .arg(entry.message.author, entry.message.channel,
             entry.message.text.simplified().left(160));
}

QString entryDetails(const Entry *entry)
{
    if (entry == nullptr)
    {
        return {};
    }
    const auto time =
        entry->message.sentAt.isValid()
            ? QLocale().toString(entry->message.sentAt.toLocalTime(),
                                 QLocale::ShortFormat)
            : QStringLiteral("Time unavailable");
    return QStringLiteral("%1 · #%2 · %3\n%4\n\n%5")
        .arg(entry->message.platform, entry->message.channel, time,
             entry->reason, entry->message.text);
}

void styleDialog(QDialog &dialog, const QString &title)
{
    dialog.setWindowTitle(title);
    dialog.resize(700, 515);
    const auto *theme = getTheme();
    auto palette = theme->palette;
    palette.setColor(QPalette::Window, theme->window.background);
    palette.setColor(QPalette::WindowText, theme->window.text);
    palette.setColor(QPalette::Base, theme->messages.backgrounds.regular);
    palette.setColor(QPalette::Text, theme->messages.textColors.regular);
    dialog.setPalette(palette);
}

QLabel *label(const QString &text, QWidget *parent)
{
    auto *widget = new QLabel(text, parent);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    return widget;
}

QPlainTextEdit *detailsBox(QWidget *parent)
{
    auto *box = new QPlainTextEdit(parent);
    box->setReadOnly(true);
    box->setAccessibleName(QStringLiteral("Selected message"));
    box->setMaximumHeight(155);
    return box;
}

QListWidget *entryList(const QString &name, QWidget *parent)
{
    auto *list = new QListWidget(parent);
    list->setAccessibleName(name);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    return list;
}

void appendEntry(QListWidget &list, const Entry &entry, size_t limit)
{
    list.insertItem(0, rowText(entry));
    if (list.count() > static_cast<int>(limit))
    {
        delete list.takeItem(list.count() - 1);
    }
}

bool jumpToEntry(const Entry &entry)
{
    const auto live = entry.liveMessage.lock();
    if (!entry.split || !live)
    {
        return false;
    }
    auto &view = entry.split->getChannelView();
    if (!view.containsMessage(live))
    {
        return false;
    }
    view.unpause(PauseReason::CatchUp);
    return view.scrollToMessage(live);
}

class CatchUpDialog : public QDialog
{
public:
    explicit CatchUpDialog(Split *split)
        : QDialog(split)
        , split_(split)
        , view_(&split->getChannelView())
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        styleDialog(*this, QStringLiteral("Catch up in this split"));
        auto *layout = new QVBoxLayout(this);
        layout->addWidget(
            label(QStringLiteral("Pause this split at your reading position. "
                                 "Mentions of your signed-in "
                                 "account, thread replies, and highlights will "
                                 "appear here as they arrive."),
                  this));
        this->status_ =
            label(QStringLiteral("Start when you are ready."), this);
        layout->addWidget(this->status_);
        this->list_ = entryList(QStringLiteral("Catch-up messages"), this);
        layout->addWidget(this->list_, 1);
        this->details_ = detailsBox(this);
        layout->addWidget(this->details_);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        this->start_ = buttons->addButton(QStringLiteral("Start and pause"),
                                          QDialogButtonBox::ActionRole);
        this->jump_ = buttons->addButton(QStringLiteral("Jump to message"),
                                         QDialogButtonBox::ActionRole);
        this->anchorButton_ =
            buttons->addButton(QStringLiteral("Return to reading position"),
                               QDialogButtonBox::ActionRole);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(this->start_, &QPushButton::clicked, this, [this] {
            if (this->active_)
            {
                this->stop();
                this->status_->setText(QStringLiteral("Catch-up stopped."));
            }
            else
            {
                this->start();
            }
        });
        connect(this->list_, &QListWidget::currentRowChanged, this, [this] {
            this->updateSelection();
        });
        connect(this->jump_, &QPushButton::clicked, this, [this] {
            const auto *entry = this->selected();
            const bool jumped = entry != nullptr && jumpToEntry(*entry);
            this->status_->setText(
                jumped
                    ? QStringLiteral(
                          "Jumped. Use Return to reading position to go back.")
                    : QStringLiteral("This message is no longer in this "
                                     "split’s scrollback."));
        });
        connect(this->anchorButton_, &QPushButton::clicked, this, [this] {
            this->returnToAnchor();
        });
        connect(view_, &ChannelView::messageAddedToChannel, this,
                [this](const MessagePtr &message) {
                    this->capture(message);
                });
        this->sourceConnection_.managedConnect(split->channelChanged, [this] {
            if (this->view_ &&
                this->originalChannel_ != this->view_->underlyingChannel())
            {
                this->stop();
                this->originalChannel_.reset();
                this->anchor_.reset();
                this->entries_.clear();
                this->list_->clear();
                this->updateSelection();
                this->status_->setText(QStringLiteral(
                    "The channel changed. Start again to catch up here."));
            }
        });
        connect(this, &QDialog::finished, this, [this] {
            this->stop();
        });
        this->updateSelection();
    }

private:
    void start()
    {
        if (!this->view_ || !this->view_->pausable() ||
            !this->view_->underlyingChannel() ||
            this->view_->underlyingChannel()->isEmpty())
        {
            this->status_->setText(QStringLiteral(
                "Open a chat in this split to start catching up."));
            return;
        }
        this->originalChannel_ = this->view_->underlyingChannel();
        this->anchor_ = this->view_->captureReadingAnchor();
        this->entries_.clear();
        this->list_->clear();
        this->active_ = true;
        this->view_->pause(PauseReason::CatchUp);
        this->start_->setText(QStringLiteral("Stop catch-up"));
        this->status_->setText(
            this->anchor_
                ? QStringLiteral("Listening for new matches. Your chat "
                                 "position is paused.")
                : QStringLiteral("Listening for new matches. There was no "
                                 "message to mark at the starting position."));
        this->updateSelection();
    }

    void stop()
    {
        this->active_ = false;
        if (this->view_)
        {
            this->view_->unpause(PauseReason::CatchUp);
        }
        this->start_->setText(QStringLiteral("Start and pause"));
    }

    void capture(const MessagePtr &message)
    {
        if (!this->active_ || !this->view_ || !message ||
            !canCapture(*message, message->flags))
        {
            return;
        }
        const auto events = classify(*message, message->flags, true);
        if (events == All)
        {
            return;
        }
        auto candidate = this->view_->publicMessageForTools(*message);
        if (!candidate ||
            std::ranges::any_of(this->entries_, [&](const auto &entry) {
                return sameMessage(entry, *candidate, message);
            }))
        {
            return;
        }
        this->entries_.push_front({std::move(*candidate), eventLabels(events),
                                   message, this->split_});
        if (this->entries_.size() > MAX_CATCH_UP_ENTRIES)
        {
            this->entries_.pop_back();
        }
        appendEntry(*this->list_, this->entries_.front(), MAX_CATCH_UP_ENTRIES);
    }

    const Entry *selected() const
    {
        const int row = this->list_->currentRow();
        return row >= 0 && static_cast<size_t>(row) < this->entries_.size()
                   ? &this->entries_[static_cast<size_t>(row)]
                   : nullptr;
    }

    void updateSelection()
    {
        const auto *entry = this->selected();
        this->details_->setPlainText(entryDetails(entry));
        this->jump_->setEnabled(entry != nullptr);
        this->anchorButton_->setEnabled(this->anchor_.has_value());
    }

    void returnToAnchor()
    {
        if (!this->view_ || !this->anchor_ || !this->split_ ||
            this->view_->underlyingChannel() != this->originalChannel_)
        {
            return;
        }
        getApp()->getWindows()->select(this->split_);
        if (!this->view_->restoreReadingAnchor(*this->anchor_))
        {
            this->status_->setText(QStringLiteral(
                "The marked position has scrolled out of the retained chat."));
            return;
        }
        if (this->active_)
        {
            this->view_->pause(PauseReason::CatchUp);
        }
        this->status_->setText(
            QStringLiteral("Returned to your reading position."));
    }

    QPointer<Split> split_;
    QPointer<ChannelView> view_;
    ChannelPtr originalChannel_;
    std::optional<ChannelView::ReadingAnchor> anchor_;
    std::deque<Entry> entries_;
    pajlada::Signals::SignalHolder sourceConnection_;
    QListWidget *list_{};
    QPlainTextEdit *details_{};
    QLabel *status_{};
    QPushButton *start_{};
    QPushButton *jump_{};
    QPushButton *anchorButton_{};
    bool active_ = false;
};

struct InboxRule {
    QString name;
    QString platform;
    QString channel;
    QString sender;
    QString keyword;
    int event = All;
    bool enabled = true;
    QColor accent;
    QDateTime snoozedUntil;

    bool isSnoozed(const QDateTime &now) const
    {
        return this->snoozedUntil.isValid() && this->snoozedUntil > now;
    }
};

QString accentName(const QColor &color)
{
    return color.isValid() ? color.name() : QString{};
}

QIcon accentIcon(const QColor &color)
{
    if (!color.isValid())
    {
        return {};
    }
    QPixmap swatch(10, 10);
    swatch.fill(color);
    return QIcon(swatch);
}

bool isPlatform(const QString &platform)
{
    return platform.isEmpty() || platform == QStringLiteral("Twitch") ||
           platform == QStringLiteral("Kick") ||
           platform == QStringLiteral("YouTube") ||
           platform == QStringLiteral("TikTok");
}

bool isRuleValid(const InboxRule &rule)
{
    if (rule.name.trimmed().isEmpty() || !isPlatform(rule.platform) ||
        (rule.event != All && rule.event != Mention && rule.event != Reply &&
         rule.event != Highlight))
    {
        return false;
    }
    return std::max({rule.name.size(), rule.channel.size(), rule.sender.size(),
                     rule.keyword.size()}) <= MAX_FIELD_CHARS;
}

bool matches(const InboxRule &rule, const SavedMessage &message, int events,
             const QDateTime &now)
{
    const auto channelCase = message.platform == QStringLiteral("YouTube")
                                 ? Qt::CaseSensitive
                                 : Qt::CaseInsensitive;
    return rule.enabled && !rule.isSnoozed(now) &&
           (rule.event == All || (events & rule.event) != 0) &&
           (rule.platform.isEmpty() || rule.platform == message.platform) &&
           (rule.channel.isEmpty() ||
            rule.channel.compare(message.channel, channelCase) == 0) &&
           (rule.sender.isEmpty() ||
            rule.sender.compare(message.author, Qt::CaseInsensitive) == 0) &&
           (rule.keyword.isEmpty() ||
            message.text.contains(rule.keyword, Qt::CaseInsensitive));
}

QString inboxRulesPath(const QString &profile)
{
    return QDir(profile).filePath(QStringLiteral("personal-inbox-rules.json"));
}

struct InboxState {
    QString entriesPath() const
    {
        return QDir(this->profile).filePath(
            QStringLiteral("personal-inbox-unread.json"));
    }

    void loadEntries()
    {
        const auto path = this->entriesPath();
        const QFileInfo info(path);
        if (!info.exists() && !info.isSymLink())
        {
            return;
        }
        QFile file(path);
        if (info.isSymLink() || !info.isFile() || info.size() > MAX_INBOX_BYTES ||
            !file.open(QIODevice::ReadOnly))
        {
            this->entryError = QStringLiteral("Could not load your unread inbox.");
            return;
        }
        const auto data = file.read(MAX_INBOX_BYTES + 1);
        const auto document = QJsonDocument::fromJson(data);
        const auto list = document.array();
        if (file.error() != QFileDevice::NoError || data.size() > MAX_INBOX_BYTES ||
            !document.isArray() || static_cast<size_t>(list.size()) > MAX_INBOX_ENTRIES)
        {
            this->entryError = QStringLiteral("The unread inbox file is invalid.");
            return;
        }
        for (const auto &item : list)
        {
            const auto row = item.toObject();
            auto platform = row.value(QStringLiteral("platform")).toString();
            auto channel = row.value(QStringLiteral("channel")).toString();
            auto author = row.value(QStringLiteral("author")).toString();
            auto text = row.value(QStringLiteral("text")).toString();
            auto id = row.value(QStringLiteral("id")).toString();
            auto reason = row.value(QStringLiteral("reason")).toString();
            const auto timestamp = QDateTime::fromString(
                row.value(QStringLiteral("sentAt")).toString(), Qt::ISODateWithMs);
            if (platform.isEmpty() || !isPlatform(platform) || channel.isEmpty() ||
                channel.size() > 512 || author.isEmpty() || author.size() > 256 ||
                text.isEmpty() || text.size() > 8192 || id.size() > 256 ||
                reason.size() > 2048)
            {
                this->entries.clear();
                this->entryError = QStringLiteral("The unread inbox file is invalid.");
                return;
            }
            this->entries.push_back(
                {SavedMessage{.messageId = std::move(id),
                              .platform = std::move(platform),
                              .channel = std::move(channel),
                              .author = std::move(author),
                              .text = std::move(text),
                              .sentAt = timestamp},
                 std::move(reason), {}, {}, true,
                 QColor(row.value(QStringLiteral("accent")).toString())});
        }
    }

    void saveEntries()
    {
        if (this->profile.isEmpty() || !this->entryError.isEmpty())
        {
            return;
        }
        QJsonArray list;
        for (const auto &entry : this->entries)
        {
            const auto &message = entry.message;
            if (!entry.unread || message.channel.size() > 512 ||
                message.author.size() > 256 || message.messageId.size() > 256)
            {
                continue;
            }
            list.append(QJsonObject{
                {QStringLiteral("platform"), message.platform},
                {QStringLiteral("channel"), message.channel},
                {QStringLiteral("author"), message.author},
                {QStringLiteral("text"), message.text.left(8192)},
                {QStringLiteral("id"), message.messageId},
                {QStringLiteral("reason"), entry.reason.left(2048)},
                {QStringLiteral("accent"), accentName(entry.accent)},
                {QStringLiteral("sentAt"), message.sentAt.toUTC().toString(Qt::ISODateWithMs)},
            });
        }

        const auto path = this->entriesPath();
        const auto data = QJsonDocument(list).toJson(QJsonDocument::Compact);
        QSaveFile file(path);
        this->entrySaveFailed =
            data.size() > MAX_INBOX_BYTES || QFileInfo(path).isSymLink() ||
            !file.open(QIODevice::WriteOnly) ||
            !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
            file.write(data) != data.size() || !file.commit();
        this->saveFinished.invoke();
    }

    void scheduleEntrySave()
    {
        if (this->profile.isEmpty() || !this->entryError.isEmpty())
        {
            return;
        }
        if (!this->saveTimer)
        {
            this->saveTimer = new QTimer(QCoreApplication::instance());
            this->saveTimer->setSingleShot(true);
            QObject::connect(this->saveTimer, &QTimer::timeout, this->saveTimer,
                             [this] { this->saveEntries(); });
            QObject::connect(QCoreApplication::instance(),
                             &QCoreApplication::aboutToQuit, this->saveTimer,
                             [this] {
                if (this->saveTimer->isActive() || this->entrySaveFailed)
                {
                    this->saveTimer->stop();
                    this->saveEntries();
                }
            });
        }
        if (!this->saveTimer->isActive())
        {
            this->saveTimer->start(1000);
        }
    }

    void load(const QString &directory)
    {
        if (this->profile == directory)
        {
            return;
        }
        if (this->saveTimer && this->saveTimer->isActive())
        {
            this->saveTimer->stop();
            this->saveEntries();
        }
        this->profile = directory;
        this->rules.clear();
        this->entries.clear();
        this->error.clear();
        this->entryError.clear();
        this->entrySaveFailed = false;
        this->hasEnabledRule = false;
        this->wantsMentions = false;
        this->hasSnoozedRule = false;
        if (directory.isEmpty())
        {
            return;
        }
        this->loadEntries();
        const auto path = inboxRulesPath(directory);
        QFile file(path);
        if (!file.exists())
        {
            return;
        }
        if (QFileInfo(path).isSymLink() || !QFileInfo(path).isFile() ||
            !file.open(QIODevice::ReadOnly) || file.size() > MAX_RULE_BYTES)
        {
            this->error =
                QStringLiteral("Could not read Personal Inbox rules.");
            return;
        }
        const auto data = file.read(MAX_RULE_BYTES + 1);
        const auto root = QJsonDocument::fromJson(data);
        if (data.size() > MAX_RULE_BYTES || !root.isArray() ||
            static_cast<size_t>(root.array().size()) > MAX_INBOX_RULES)
        {
            this->error =
                QStringLiteral("The Personal Inbox rule file is invalid.");
            return;
        }
        for (const auto &value : root.array())
        {
            const auto object = value.toObject();
            InboxRule rule{
                .name = object.value(QStringLiteral("name")).toString(),
                .platform = object.value(QStringLiteral("platform")).toString(),
                .channel = object.value(QStringLiteral("channel")).toString(),
                .sender = object.value(QStringLiteral("sender")).toString(),
                .keyword = object.value(QStringLiteral("keyword")).toString(),
                .event = object.value(QStringLiteral("event")).toInt(-1),
                .enabled =
                    object.value(QStringLiteral("enabled")).toBool(false),
                .accent = QColor(object.value(QStringLiteral("accent")).toString()),
                .snoozedUntil = QDateTime::fromString(
                    object.value(QStringLiteral("snoozedUntil")).toString(),
                    Qt::ISODateWithMs),
            };
            if (!isRuleValid(rule))
            {
                this->rules.clear();
                this->error =
                    QStringLiteral("The Personal Inbox rule file is invalid.");
                return;
            }
            this->rules.push_back(std::move(rule));
        }
        this->updateFlags();
    }

    bool store(std::vector<InboxRule> next)
    {
        if (!this->error.isEmpty() || this->profile.isEmpty() ||
            next.size() > MAX_INBOX_RULES)
        {
            return false;
        }
        QJsonArray list;
        for (const auto &rule : next)
        {
            list.push_back(QJsonObject{
                {QStringLiteral("name"), rule.name},
                {QStringLiteral("platform"), rule.platform},
                {QStringLiteral("channel"), rule.channel},
                {QStringLiteral("sender"), rule.sender},
                {QStringLiteral("keyword"), rule.keyword},
                {QStringLiteral("event"), rule.event},
                {QStringLiteral("enabled"), rule.enabled},
                {QStringLiteral("accent"), accentName(rule.accent)},
                {QStringLiteral("snoozedUntil"),
                 rule.snoozedUntil.toUTC().toString(Qt::ISODateWithMs)},
            });
        }
        const auto path = inboxRulesPath(this->profile);
        if (QFileInfo(path).isSymLink())
        {
            return false;
        }
        const auto bytes = QJsonDocument(list).toJson(QJsonDocument::Compact);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) ||
            !file.setPermissions(QFileDevice::ReadOwner |
                                 QFileDevice::WriteOwner) ||
            file.write(bytes) != bytes.size() || !file.commit())
        {
            return false;
        }
        this->rules = std::move(next);
        this->updateFlags();
        return true;
    }

    void updateFlags()
    {
        this->hasEnabledRule =
            std::ranges::any_of(this->rules, &InboxRule::enabled);
        this->wantsMentions =
            std::ranges::any_of(this->rules, [](const InboxRule &rule) {
                return rule.enabled && rule.event == Mention;
            });
        this->hasSnoozedRule =
            std::ranges::any_of(this->rules, [](const InboxRule &rule) {
                return rule.enabled && rule.snoozedUntil.isValid();
            });
    }

    QString profile;
    QString error;
    std::vector<InboxRule> rules;
    std::deque<Entry> entries;
    pajlada::Signals::NoArgSignal entryAdded;
    pajlada::Signals::NoArgSignal saveFinished;
    QString entryError;
    QPointer<QTimer> saveTimer;
    bool entrySaveFailed = false;
    bool hasEnabledRule = false;
    bool wantsMentions = false;
    bool hasSnoozedRule = false;
};

InboxState &inbox()
{
    static InboxState state;
    state.load(getApp()->getPaths().miscDirectory);
    return state;
}

constexpr size_t MAX_GROUP_SCAN_PER_ROOM = 200;
constexpr size_t MAX_GROUP_RESULTS_PER_ROOM = 24;
constexpr auto GROUP_ROOM_ROLE = Qt::UserRole;
constexpr auto GROUP_ENTRY_ROLE = Qt::UserRole + 1;

Channel::Type roomChannelType(OpenChannelPlatform platform)
{
    switch (platform)
    {
        case OpenChannelPlatform::Twitch:
            return Channel::Type::Twitch;
        case OpenChannelPlatform::Kick:
            return Channel::Type::Kick;
        case OpenChannelPlatform::YouTube:
            return Channel::Type::YouTube;
        case OpenChannelPlatform::TikTok:
            return Channel::Type::TikTok;
    }
    return Channel::Type::None;
}

bool matchesGroupRoom(const ChannelPtr &channel, const CreatorGroupLink &room)
{
    if (!channel || channel->isEmpty() ||
        channel->getType() != roomChannelType(room.target.platform))
    {
        return false;
    }
    if (const auto *twitch = dynamic_cast<const TwitchChannel *>(channel.get());
        twitch && twitch->isAnonymous() != room.anonymous)
    {
        return false;
    }
    const auto target =
        normalizeNamedChannelTarget(room.target.platform, channel->getName());
    if (!target)
    {
        return false;
    }
    if (target->source == room.target.source)
    {
        return true;
    }
    if (const auto *youtube =
            dynamic_cast<const YouTubeChannel *>(channel.get()))
    {
        return (!youtube->videoID().isEmpty() &&
                room.target.source ==
                    QStringLiteral("video:") + youtube->videoID()) ||
               (!target->source.startsWith(u"video:") &&
                !youtube->channelID().isEmpty() &&
                room.target.source ==
                    QStringLiteral("channel:") + youtube->channelID());
    }
    return false;
}

Split *findGroupRoomSplit(const CreatorGroupLink &room,
                          const QWidget *preferredWindow,
                          bool directOnly = false)
{
    Split *best = nullptr;
    int bestScore = -1;
    for (auto *window : getApp()->getWindows()->windows())
    {
        if (!window || window->getType() == WindowType::Attached)
        {
            continue;
        }
        auto &notebook = window->getNotebook();
        for (int i = 0; i < notebook.getPageCount(); ++i)
        {
            const auto *page =
                dynamic_cast<SplitContainer *>(notebook.getPageAt(i));
            if (page == nullptr)
            {
                continue;
            }
            for (auto *split : page->getSplits())
            {
                if (split == nullptr)
                {
                    continue;
                }
                const auto channel = split->getChannel();
                const auto *multi = dynamic_cast<MultiChannel *>(channel.get());
                const bool direct = matchesGroupRoom(channel, room);
                if (!direct && (directOnly || !multi ||
                                !std::ranges::any_of(
                                    multi->channels(), [&](const auto &child) {
                                        return matchesGroupRoom(child.channel,
                                                                room);
                                    })))
                {
                    continue;
                }
                const int score = 8 * direct + 4 * (window == preferredWindow) +
                                  2 * (page == notebook.getSelectedPage()) +
                                  (split == page->getSelectedSplit());
                if (score > bestScore)
                {
                    best = split;
                    bestScore = score;
                }
            }
        }
    }
    return best;
}

bool groupMessageOriginMatches(const ChannelView &view, const Message &message,
                               const CreatorGroupLink &room)
{
    const auto source = view.inferChannel(message);
    if (!matchesGroupRoom(source, room))
    {
        return false;
    }
    // Shared Chat can show a copy in each participating room. Only list the
    // originating copy when its source room is identified.
    if (!message.sharedChatSourceId.isEmpty())
    {
        const auto *twitch = dynamic_cast<const TwitchChannel *>(source.get());
        return twitch && twitch->roomId() == message.sharedChatSourceId;
    }
    return true;
}

void focusGroupRoom(Split &split)
{
    if (auto *window = qobject_cast<Window *>(split.window()))
    {
        if (window->isMinimized())
        {
            window->showNormal();
        }
        else
        {
            window->show();
        }
        window->raise();
        window->activateWindow();
    }
    getApp()->getWindows()->select(&split);
    split.setFocus(Qt::OtherFocusReason);
}

struct GroupRoomPreview {
    QString status;
    std::vector<Entry> entries;
};

GroupRoomPreview buildGroupRoomPreview(const CreatorGroupLink &room,
                                       const QWidget *window, bool unreadOnly)
{
    GroupRoomPreview preview;
    auto *split = findGroupRoomSplit(room, window);
    if (split == nullptr)
    {
        preview.status = QStringLiteral("Room not open");
        return preview;
    }

    auto &view = split->getChannelView();
    const auto snapshot =
        view.channel()->getMessageSnapshot(MAX_GROUP_SCAN_PER_ROOM);
    const auto lastRead = view.lastReadMessageForTools();
    const auto marker =
        lastRead ? std::ranges::find(snapshot, lastRead) : snapshot.end();
    const bool hasMarker = marker != snapshot.end();
    if (unreadOnly && !hasMarker)
    {
        preview.status = snapshot.empty()
                             ? QStringLiteral("No retained chat yet")
                             : QStringLiteral("Read marker unavailable");
        return preview;
    }

    const auto boundary = hasMarker ? std::next(marker) : snapshot.begin();
    for (auto i = snapshot.end();
         i != boundary && preview.entries.size() < MAX_GROUP_RESULTS_PER_ROOM;)
    {
        const auto &message = *--i;
        if (!message || !canCapture(*message, message->flags, true) ||
            !groupMessageOriginMatches(view, *message, room))
        {
            continue;
        }
        const int events = classify(*message, message->flags, true);
        if (events == All && !unreadOnly)
        {
            continue;
        }
        auto candidate = view.publicMessageForTools(*message);
        if (!candidate ||
            std::ranges::any_of(preview.entries, [&](const auto &entry) {
                return sameMessage(entry, *candidate, message);
            }))
        {
            continue;
        }
        auto reason = eventLabels(events);
        if (hasMarker)
        {
            reason = reason.isEmpty()
                         ? QStringLiteral("Unread")
                         : QStringLiteral("Unread · %1").arg(reason);
        }
        preview.entries.push_back(
            {std::move(*candidate), std::move(reason), message, split});
    }

    if (preview.entries.empty())
    {
        preview.status = snapshot.empty()
                             ? QStringLiteral("No retained chat yet")
                         : hasMarker ? QStringLiteral("No unread matches")
                                     : QStringLiteral("No recent matches");
    }
    else
    {
        preview.status =
            hasMarker ? QStringLiteral("Unread")
                      : QStringLiteral("Recent · read marker unavailable");
    }
    return preview;
}

class GroupCatchUpDialog final : public QDialog
{
public:
    explicit GroupCatchUpDialog(QWidget *parent)
        : QDialog(parent)
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        styleDialog(*this, QStringLiteral("Catch up across rooms"));
        auto *layout = new QVBoxLayout(this);
        auto *form = new QFormLayout;
        this->group_ = new QComboBox(this);
        this->group_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->group_->setMinimumContentsLength(8);
        this->group_->setAccessibleName(QStringLiteral("Creator group"));
        auto *groupRow = new QHBoxLayout;
        groupRow->addWidget(this->group_, 1);
        auto *manage = new QPushButton(QStringLiteral("Manage groups…"), this);
        groupRow->addWidget(manage);
        form->addRow(QStringLiteral("Creator group"), groupRow);
        this->filter_ = new QComboBox(this);
        this->filter_->addItem(QStringLiteral("Replies and highlights"));
        this->filter_->addItem(QStringLiteral("Unread chat"));
        form->addRow(QStringLiteral("&Show"), this->filter_);
        layout->addLayout(form);

        this->rooms_ = new QTreeWidget(this);
        this->rooms_->setHeaderHidden(true);
        this->rooms_->setAccessibleName(
            QStringLiteral("Catch-up rooms and messages"));
        this->rooms_->setUniformRowHeights(true);
        this->rooms_->setTextElideMode(Qt::ElideRight);
        this->rooms_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        layout->addWidget(this->rooms_, 1);

        this->details_ = detailsBox(this);
        layout->addWidget(this->details_);
        this->status_ = label({}, this);
        layout->addWidget(this->status_);

        auto *actions = new QHBoxLayout;
        auto *refresh = new QPushButton(QStringLiteral("&Refresh"), this);
        this->mute_ = new QPushButton(QStringLiteral("Mute room here"), this);
        this->open_ = new QPushButton(QStringLiteral("Open room"), this);
        actions->addWidget(refresh);
        actions->addWidget(this->mute_);
        actions->addStretch();
        actions->addWidget(this->open_);
        layout->addLayout(actions);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        this->jump_ = buttons->addButton(QStringLiteral("Show message in chat"),
                                         QDialogButtonBox::ActionRole);
        this->jump_->setAutoDefault(false);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(refresh, &QPushButton::clicked, this, [this] {
            this->loadGroups();
        });
        connect(manage, &QPushButton::clicked, this, [this] {
            const auto result = manageCreatorGroups(
                this, getApp()->getPaths().miscDirectory,
                getSettings()->isSaveEnabled(), [this] {
                    this->loadGroups();
                });
            if (!result)
            {
                this->status_->setText(result.error());
            }
        });
        connect(this->group_, &QComboBox::currentIndexChanged, this, [this] {
            this->render();
        });
        connect(this->filter_, &QComboBox::currentIndexChanged, this, [this] {
            this->render();
        });
        connect(this->rooms_, &QTreeWidget::currentItemChanged, this, [this] {
            this->updateSelection();
        });
        connect(this->rooms_, &QTreeWidget::itemDoubleClicked, this,
                [this](const QTreeWidgetItem *item) {
                    if (item && item->parent())
                    {
                        this->jump();
                    }
                });
        connect(this->mute_, &QPushButton::clicked, this, [this] {
            const auto *room = this->selectedRoom();
            if (room == nullptr)
            {
                return;
            }
            const auto key = room->label();
            if (!this->muted_.remove(key))
            {
                this->muted_.insert(key);
            }
            this->render(this->selectedRoomIndex());
        });
        connect(this->open_, &QPushButton::clicked, this, [this] {
            this->openRoom();
        });
        connect(this->jump_, &QPushButton::clicked, this, [this] {
            this->jump();
        });
        this->loadGroups();
    }

private:
    const CreatorGroup *selectedGroup() const
    {
        const auto index = this->group_->currentIndex();
        return index >= 0 && static_cast<size_t>(index) < this->groups_.size()
                   ? &this->groups_[static_cast<size_t>(index)]
                   : nullptr;
    }

    int selectedRoomIndex() const
    {
        auto *item = this->rooms_->currentItem();
        return item == nullptr ? -1 : item->data(0, GROUP_ROOM_ROLE).toInt();
    }

    const CreatorGroupLink *selectedRoom() const
    {
        const auto *group = this->selectedGroup();
        const auto index = this->selectedRoomIndex();
        return group && index >= 0 &&
                       static_cast<size_t>(index) < group->channels.size()
                   ? &group->channels[static_cast<size_t>(index)]
                   : nullptr;
    }

    const Entry *selectedEntry() const
    {
        auto *item = this->rooms_->currentItem();
        if (!item || !item->parent())
        {
            return nullptr;
        }
        const auto index =
            static_cast<size_t>(item->data(0, GROUP_ENTRY_ROLE).toInt());
        return index < this->entries_.size() ? &this->entries_[index] : nullptr;
    }

    void loadGroups()
    {
        const auto previous = this->group_->currentText();
        const int previousRoom = this->selectedRoomIndex();
        auto result = loadCreatorGroups(getApp()->getPaths().miscDirectory);
        this->error_ = result ? QString{} : result.error();
        this->groups_ =
            result ? std::move(*result) : std::vector<CreatorGroup>{};
        {
            const QSignalBlocker blocked(this->group_);
            this->group_->clear();
            for (const auto &group : this->groups_)
            {
                this->group_->addItem(group.name);
            }
            this->group_->setCurrentIndex(
                std::max(0, this->group_->findText(previous)));
        }
        this->render(previousRoom);
    }

    void render(int preferredRoom = 0)
    {
        const QSignalBlocker blocked(this->rooms_);
        this->rooms_->clear();
        this->entries_.clear();
        const auto *group = this->selectedGroup();
        if (group == nullptr || group->channels.empty())
        {
            this->status_->setText(
                !this->error_.isEmpty() ? this->error_
                : group
                    ? QStringLiteral("This group has no rooms. Add rooms in "
                                     "Creator Groups.")
                    : QStringLiteral(
                          "Create a group in Creator Groups to get started."));
            this->updateSelection();
            return;
        }

        QWidget *window = this->parentWidget();
        for (size_t i = 0; i < group->channels.size(); ++i)
        {
            const auto &room = group->channels[i];
            const auto roomIndex = static_cast<int>(i);
            auto *header = new QTreeWidgetItem(this->rooms_);
            header->setData(0, GROUP_ROOM_ROLE, roomIndex);
            const auto name = room.label();
            if (this->muted_.contains(name))
            {
                header->setText(0, QStringLiteral("%1 · Muted here").arg(name));
                continue;
            }
            auto preview = buildGroupRoomPreview(
                room, window, this->filter_->currentIndex() == 1);
            header->setText(
                0, QStringLiteral("%1 · %2").arg(name, preview.status));
            for (auto &entry : preview.entries)
            {
                auto *item = new QTreeWidgetItem(header);
                item->setData(0, GROUP_ROOM_ROLE, roomIndex);
                item->setData(0, GROUP_ENTRY_ROLE,
                              static_cast<int>(this->entries_.size()));
                item->setText(
                    0, QStringLiteral("%1 · %2 · %3")
                           .arg(entry.reason, entry.message.author,
                                entry.message.text.simplified().left(160)));
                this->entries_.push_back(std::move(entry));
            }
            header->setExpanded(true);
        }
        this->rooms_->setCurrentItem(this->rooms_->topLevelItem(std::clamp(
            preferredRoom, 0, this->rooms_->topLevelItemCount() - 1)));
        this->status_->setText(
            QStringLiteral(
                "Up to %1 matches per room from its latest %2 retained "
                "messages. Refresh for newer messages. Room mutes apply here.")
                .arg(MAX_GROUP_RESULTS_PER_ROOM)
                .arg(MAX_GROUP_SCAN_PER_ROOM));
        this->updateSelection();
    }

    void updateSelection()
    {
        const auto *room = this->selectedRoom();
        const auto *entry = this->selectedEntry();
        this->mute_->setEnabled(room != nullptr);
        this->open_->setEnabled(room != nullptr);
        this->jump_->setEnabled(entry != nullptr);
        this->mute_->setText(room && this->muted_.contains(room->label())
                                 ? QStringLiteral("Unmute room here")
                                 : QStringLiteral("Mute room here"));
        this->details_->setPlainText(entryDetails(entry));
    }

    void jump()
    {
        const auto *entry = this->selectedEntry();
        const auto *room = this->selectedRoom();
        const auto message = entry ? entry->liveMessage.lock() : nullptr;
        if (room && message && entry->split)
        {
            auto &view = entry->split->getChannelView();
            if (groupMessageOriginMatches(view, *message, *room) &&
                view.scrollToMessage(message))
            {
                focusGroupRoom(*entry->split);
                this->close();
                return;
            }
        }
        this->status_->setText(
            QStringLiteral("This message is outside the current chat view. "
                           "Refresh, or open its room."));
    }

    void openRoom()
    {
        const auto *room = this->selectedRoom();
        if (!room)
        {
            return;
        }
        auto *owner = this->parentWidget();
        if (auto *split = findGroupRoomSplit(*room, owner, true))
        {
            focusGroupRoom(*split);
            this->close();
            return;
        }
        auto platform = MultiChannel::Platform::Twitch;
        switch (room->target.platform)
        {
            case OpenChannelPlatform::Kick:
                platform = MultiChannel::Platform::Kick;
                break;
            case OpenChannelPlatform::YouTube:
                platform = MultiChannel::Platform::YouTube;
                break;
            case OpenChannelPlatform::TikTok:
                platform = MultiChannel::Platform::TikTok;
                break;
            case OpenChannelPlatform::Twitch:
                break;
        }
        const auto channel =
            MultiChannel::Spec{platform, room->target.source, room->anonymous}
                .resolve();
        if (!channel || channel->isEmpty())
        {
            this->status_->setText(QStringLiteral("Could not open this room."));
            return;
        }
        auto *window = qobject_cast<Window *>(owner);
        if (window == nullptr || window->getType() == WindowType::Attached)
        {
            window = &getApp()->getWindows()->getMainWindow();
        }
        auto *split =
            window->getNotebook().addPage(true)->appendNewSplit(false);
        split->setChannel(channel);
        focusGroupRoom(*split);
        this->close();
    }

    std::vector<CreatorGroup> groups_;
    std::vector<Entry> entries_;
    QSet<QString> muted_;
    QString error_;
    QComboBox *group_{};
    QComboBox *filter_{};
    QTreeWidget *rooms_{};
    QPlainTextEdit *details_{};
    QLabel *status_{};
    QPushButton *mute_{};
    QPushButton *open_{};
    QPushButton *jump_{};
};

std::optional<InboxRule> editRule(QWidget *parent, const InboxRule &initial)
{
    QDialog dialog(parent);
    styleDialog(dialog, QStringLiteral("Personal Inbox rule"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    const auto field = [&dialog, form](const QString &caption,
                                       const QString &text) {
        auto *control = new QLineEdit(text, &dialog);
        control->setMaxLength(MAX_FIELD_CHARS);
        form->addRow(caption, control);
        return control;
    };
    auto *name = field(QStringLiteral("&Name"), initial.name);
    auto *event = new QComboBox(&dialog);
    for (const auto type : {All, Mention, Reply, Highlight})
    {
        event->addItem(eventName(type), type);
    }
    event->setCurrentIndex(event->findData(initial.event));
    form->addRow(QStringLiteral("&Event"), event);
    auto *platform = new QComboBox(&dialog);
    platform->addItem(QStringLiteral("Any platform"), QString{});
    for (const auto &provider :
         {QStringLiteral("Twitch"), QStringLiteral("Kick"),
          QStringLiteral("YouTube"), QStringLiteral("TikTok")})
    {
        platform->addItem(provider, provider);
    }
    platform->setCurrentIndex(platform->findData(initial.platform));
    form->addRow(QStringLiteral("&Platform"), platform);
    auto *channel =
        field(QStringLiteral("&Channel or source"), initial.channel);
    auto *sender = field(QStringLiteral("&Sender username"), initial.sender);
    auto *keyword = field(QStringLiteral("Text &contains"), initial.keyword);
    auto accent = initial.accent;
    auto *colorRow = new FlowLayout(FlowLayout::Options{0, 6, 4});
    auto *choose = new QPushButton(QStringLiteral("Choose color…"), &dialog);
    auto *reset = new QPushButton(QStringLiteral("Use default"), &dialog);
    colorRow->addWidget(choose);
    colorRow->addWidget(reset);
    form->addRow(QStringLiteral("Rule color"), colorRow);
    const auto showColor = [&] {
        choose->setIcon(accentIcon(accent));
        choose->setToolTip(accent.isValid() ? accentName(accent)
                                           : QStringLiteral("Default color"));
        reset->setEnabled(accent.isValid());
    };
    showColor();
    QObject::connect(choose, &QPushButton::clicked, &dialog, [&] {
        const auto chosen = QColorDialog::getColor(
            accent, &dialog, QStringLiteral("Choose an inbox rule color"));
        if (chosen.isValid())
        {
            accent = chosen;
            showColor();
        }
    });
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&] {
        accent = QColor{};
        showColor();
    });
    auto *enabled =
        new QCheckBox(QStringLiteral("Route matches to my inbox"), &dialog);
    enabled->setChecked(initial.enabled);
    form->addRow(enabled);
    layout->addWidget(
        label(QStringLiteral("Channel, sender, and text are optional. A "
                             "message must match every field you fill in."),
              &dialog));
    const auto result = [&] {
        auto username = sender->text().trimmed();
        if (username.startsWith(u'@'))
        {
            username.remove(0, 1);
        }
        auto source = channel->text().trimmed();
        if (source.startsWith(u'#'))
        {
            source.remove(0, 1);
        }
        return InboxRule{
            .name = name->text().trimmed(),
            .platform = platform->currentData().toString(),
            .channel = source,
            .sender = username,
            .keyword = keyword->text().trimmed(),
            .event = event->currentData().toInt(),
            .enabled = enabled->isChecked(),
            .accent = accent,
            .snoozedUntil = initial.snoozedUntil,
        };
    };
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::Save)->setEnabled(isRuleValid(result()));
    QObject::connect(name, &QLineEdit::textChanged, &dialog, [&] {
        buttons->button(QDialogButtonBox::Save)
            ->setEnabled(isRuleValid(result()));
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                     &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    return dialog.exec() == QDialog::Accepted ? std::optional(result())
                                              : std::nullopt;
}

class PersonalInboxDialog : public QDialog
{
public:
    explicit PersonalInboxDialog(QWidget *parent)
        : QDialog(parent)
        , state_(inbox())
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        styleDialog(*this, QStringLiteral("Personal Inbox"));
        auto *layout = new QVBoxLayout(this);
        auto *tabs = new QTabWidget(this);
        layout->addWidget(tabs);

        auto *mail = new QWidget(tabs);
        auto *mailLayout = new QVBoxLayout(mail);
        mailLayout->addWidget(
            label(QStringLiteral("Matches from chats open in this app. "
                                 "Unread matches stay in this profile after a restart."),
                  mail));
        auto *searchRow = new QHBoxLayout;
        this->search_ = new QLineEdit(mail);
        this->search_->setAccessibleName(QStringLiteral("Search Inbox"));
        this->search_->setPlaceholderText(QStringLiteral("Find a label, chatter, channel, or message"));
        this->search_->setClearButtonEnabled(true);
        searchRow->addWidget(this->search_, 1);
        auto *labels = new QPushButton(QStringLiteral("Labels…"), mail);
        searchRow->addWidget(labels);
        mailLayout->addLayout(searchRow);
        this->unreadOnly_ = new QCheckBox(QStringLiteral("Only unread"), mail);
        mailLayout->addWidget(this->unreadOnly_);
        this->entries_ = entryList(QStringLiteral("Inbox messages"), mail);
        mailLayout->addWidget(this->entries_, 1);
        this->details_ = detailsBox(mail);
        mailLayout->addWidget(this->details_);
        auto *mailButtons = new QHBoxLayout;
        auto *jump = new QPushButton(QStringLiteral("Jump to message"), mail);
        auto *mark = new QPushButton(QStringLiteral("Mark read"), mail);
        auto *clear = new QPushButton(QStringLiteral("Clear inbox"), mail);
        mailButtons->addWidget(jump);
        mailButtons->addWidget(mark);
        mailButtons->addWidget(clear);
        mailLayout->addLayout(mailButtons);
        tabs->addTab(mail, QStringLiteral("Inbox"));

        auto *rules = new QWidget(tabs);
        auto *rulesLayout = new QVBoxLayout(rules);
        rulesLayout->addWidget(label(
            QStringLiteral(
                "Rules determine which new public messages are collected."),
            rules));
        this->rules_ = entryList(QStringLiteral("Inbox rules"), rules);
        rulesLayout->addWidget(this->rules_, 1);
        auto *ruleButtons = new FlowLayout(FlowLayout::Options{0, 6, 4});
        auto *add = new QPushButton(QStringLiteral("Add rule…"), rules);
        auto *edit = new QPushButton(QStringLiteral("Edit rule…"), rules);
        auto *remove = new QPushButton(QStringLiteral("Remove rule"), rules);
        auto *snooze = new QPushButton(QStringLiteral("Snooze rule"), rules);
        auto *snoozeMenu = new QMenu(snooze);
        snoozeMenu->addAction(QStringLiteral("15 minutes"), this, [this] {
            this->snoozeSelectedRule(QDateTime::currentDateTimeUtc().addSecs(15 * 60));
        });
        snoozeMenu->addAction(QStringLiteral("1 hour"), this, [this] {
            this->snoozeSelectedRule(QDateTime::currentDateTimeUtc().addSecs(60 * 60));
        });
        snoozeMenu->addAction(QStringLiteral("Until tomorrow"), this, [this] {
            this->snoozeSelectedRule(QDate::currentDate().addDays(1).startOfDay(
                QTimeZone::systemTimeZone()));
        });
        snoozeMenu->addSeparator();
        auto *resume = snoozeMenu->addAction(QStringLiteral("Resume collecting"), this,
                                             [this] { this->snoozeSelectedRule({}); });
        snooze->setMenu(snoozeMenu);
        ruleButtons->addWidget(add);
        ruleButtons->addWidget(edit);
        ruleButtons->addWidget(snooze);
        ruleButtons->addWidget(remove);
        this->ruleWakeup_ = new QTimer(this);
        this->ruleWakeup_->setSingleShot(true);
        connect(this->ruleWakeup_, &QTimer::timeout, this,
                [this] { this->reloadRules(); });
        rulesLayout->addLayout(ruleButtons);
        tabs->addTab(rules, QStringLiteral("Rules"));
        this->status_ = label({}, this);
        layout->addWidget(this->status_);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(tabs, &QTabWidget::currentChanged, this, [this] {
            this->updateStatus();
        });

        const auto updateEntry = [this, jump, mark, clear] {
            const auto *entry = this->selectedEntry();
            this->details_->setPlainText(entryDetails(entry));
            jump->setEnabled(entry != nullptr);
            mark->setEnabled(entry != nullptr);
            mark->setText(entry && !entry->unread ? QStringLiteral("Mark unread")
                                                  : QStringLiteral("Mark read"));
            clear->setEnabled(!this->state_.entries.empty());
        };
        QObject::connect(labels, &QPushButton::clicked, this, [this] {
            const auto *entry = this->selectedEntry();
            showChatterLabels(this, getApp()->getPaths().miscDirectory,
                              entry ? entry->message.platform : QString{},
                              entry ? entry->message.author : QString{});
        });
        QObject::connect(this->search_, &QLineEdit::textChanged, this,
                         [this, updateEntry] {
            this->applyMessageSearch();
            updateEntry();
        });
        const auto updateRule = [this, add, edit, remove, snooze] {
            const bool ready = this->state_.error.isEmpty();
            const bool selected = this->rules_->currentRow() >= 0;
            add->setEnabled(ready &&
                            this->state_.rules.size() < MAX_INBOX_RULES);
            edit->setEnabled(ready && selected);
            remove->setEnabled(ready && selected);
            const auto *rule = this->selectedRule();
            snooze->setEnabled(ready && rule && rule->enabled);
        };
        connect(snoozeMenu, &QMenu::aboutToShow, this, [this, resume] {
            const auto *rule = this->selectedRule();
            resume->setEnabled(rule && rule->isSnoozed(QDateTime::currentDateTimeUtc()));
        });
        connect(this->unreadOnly_, &QCheckBox::toggled, this, [this, updateEntry] {
            this->applyMessageSearch();
            updateEntry();
        });
        connect(this->entries_, &QListWidget::currentRowChanged, this,
                updateEntry);
        connect(this->rules_, &QListWidget::currentRowChanged, this,
                updateRule);
        connect(mark, &QPushButton::clicked, this, [this, updateEntry] {
            if (const auto *entry = this->selectedEntry())
            {
                this->setSelectedUnread(!entry->unread);
                updateEntry();
            }
        });
        connect(jump, &QPushButton::clicked, this, [this, updateEntry] {
            const auto *entry = this->selectedEntry();
            if (entry && jumpToInboxEntry(*entry))
            {
                this->setSelectedUnread(false);
                updateEntry();
                this->status_->setText(QStringLiteral("Jumped to the message."));
            }
            else
            {
                this->status_->setText(QStringLiteral(
                    "The message is outside the open chats’ scrollback. Its text is shown here."));
            }
        });
        connect(clear, &QPushButton::clicked, this, [this, updateEntry] {
            if (QMessageBox::question(
                    this, QStringLiteral("Clear Personal Inbox"),
                    QStringLiteral(
                        "Clear the messages collected in your inbox?")) ==
                QMessageBox::Yes)
            {
                this->state_.entries.clear();
                this->entries_->clear();
                this->state_.scheduleEntrySave();
                updateEntry();
                this->updateStatus();
            }
        });
        connect(add, &QPushButton::clicked, this, [this, updateRule] {
            if (auto rule = editRule(this, {}))
            {
                auto next = this->state_.rules;
                next.push_back(std::move(*rule));
                this->saveRules(std::move(next));
                updateRule();
            }
        });
        connect(edit, &QPushButton::clicked, this, [this] {
            const int row = this->rules_->currentRow();
            if (row >= 0 &&
                static_cast<size_t>(row) < this->state_.rules.size())
            {
                if (auto rule = editRule(
                        this, this->state_.rules[static_cast<size_t>(row)]))
                {
                    auto next = this->state_.rules;
                    next[static_cast<size_t>(row)] = std::move(*rule);
                    this->saveRules(std::move(next));
                }
            }
        });
        connect(remove, &QPushButton::clicked, this, [this, updateRule] {
            const int row = this->rules_->currentRow();
            if (row >= 0 &&
                static_cast<size_t>(row) < this->state_.rules.size() &&
                QMessageBox::question(
                    this, QStringLiteral("Remove inbox rule"),
                    QStringLiteral("Remove this rule? Collected messages stay "
                                   "in your inbox.")) == QMessageBox::Yes)
            {
                auto next = this->state_.rules;
                next.erase(next.begin() + row);
                this->saveRules(std::move(next));
                updateRule();
            }
        });
        this->labels_ = loadChatterLabels(getApp()->getPaths().miscDirectory).value_or(ChatterLabels{});
        for (const auto &entry : this->state_.entries)
        {
            auto *row = new QListWidgetItem(accentIcon(entry.accent), this->labeledRow(entry),
                                            this->entries_);
            setUnreadFont(*row, entry.unread);
        }
        this->reloadRules();
        updateEntry();
        updateRule();
        this->updateStatus();
        this->connections_.managedConnect(chatterLabelsChanged(), [this, updateEntry](const QString &directory) {
            if (directory != getApp()->getPaths().miscDirectory)
            {
                return;
            }
            this->labels_ = loadChatterLabels(directory).value_or(ChatterLabels{});
            for (int row = 0; row < this->entries_->count(); ++row)
            {
                this->entries_->item(row)->setText(this->labeledRow(this->state_.entries[row]));
            }
            this->applyMessageSearch();
            updateEntry();
        });
        this->connections_.managedConnect(this->state_.saveFinished,
                                          [this] { this->updateStatus(); });
        this->connections_.managedConnect(
            this->state_.entryAdded, [this, updateEntry] {
                appendEntry(*this->entries_, this->state_.entries.front(),
                            MAX_INBOX_ENTRIES);
                this->entries_->item(0)->setText(this->labeledRow(this->state_.entries.front()));
                const auto &entry = this->state_.entries.front();
                this->entries_->item(0)->setIcon(accentIcon(entry.accent));
                setUnreadFont(*this->entries_->item(0), true);
                this->entries_->item(0)->setHidden(!this->messageMatches(entry));
                updateEntry();
                this->updateStatus();
            });
    }

private:
    static void setUnreadFont(QListWidgetItem &row, bool unread)
    {
        auto font = row.font();
        font.setBold(unread);
        row.setFont(font);
    }

    void setSelectedUnread(bool unread)
    {
        if (this->selectedEntry() == nullptr)
        {
            return;
        }
        const auto row = this->entries_->currentRow();
        this->state_.entries[static_cast<size_t>(row)].unread = unread;
        setUnreadFont(*this->entries_->item(row), unread);
        this->applyMessageSearch();
        this->state_.scheduleEntrySave();
        this->updateStatus();
    }

    static bool jumpToInboxEntry(const Entry &entry)
    {
        if (jumpToEntry(entry))
        {
            return true;
        }
        if (entry.message.messageId.isEmpty())
        {
            return false;
        }
        for (auto *window : getApp()->getWindows()->windows())
        {
            auto &notebook = window->getNotebook();
            for (int i = 0; i < notebook.getPageCount(); ++i)
            {
                const auto *page = dynamic_cast<SplitContainer *>(notebook.getPageAt(i));
                if (!page)
                {
                    continue;
                }
                for (auto *split : page->getSplits())
                {
                    if (split->getChannelView().scrollToMessageId(
                            entry.message.messageId, &entry.message))
                    {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    QString labeledRow(const Entry &entry) const
    {
        const auto label = chatterLabelFor(this->labels_, entry.message.platform,
                                           entry.message.author);
        return label.isEmpty() ? rowText(entry)
                               : QStringLiteral("%1 · %2").arg(label, rowText(entry));
    }

    bool messageMatches(const Entry &entry) const
    {
        if (this->unreadOnly_->isChecked() && !entry.unread)
        {
            return false;
        }
        const auto query = this->search_->text().trimmed();
        return query.isEmpty() || entry.message.text.contains(query, Qt::CaseInsensitive) ||
               entry.message.author.contains(query, Qt::CaseInsensitive) ||
               entry.message.channel.contains(query, Qt::CaseInsensitive) ||
               chatterLabelFor(this->labels_, entry.message.platform, entry.message.author)
                   .contains(query, Qt::CaseInsensitive);
    }

    void applyMessageSearch()
    {
        for (int row = 0; row < this->entries_->count(); ++row)
        {
            this->entries_->item(row)->setHidden(!this->messageMatches(this->state_.entries[row]));
        }
        if (this->entries_->currentItem() && this->entries_->currentItem()->isHidden())
        {
            this->entries_->setCurrentRow(-1);
        }
    }

    const Entry *selectedEntry() const
    {
        const auto row = this->entries_->currentRow();
        return row >= 0 && !this->entries_->item(row)->isHidden() &&
                       static_cast<size_t>(row) < this->state_.entries.size()
                   ? &this->state_.entries[static_cast<size_t>(row)]
                   : nullptr;
    }

    const InboxRule *selectedRule() const
    {
        const auto index = this->rules_->currentRow();
        return index >= 0 && static_cast<size_t>(index) < this->state_.rules.size()
                   ? &this->state_.rules[static_cast<size_t>(index)]
                   : nullptr;
    }

    void snoozeSelectedRule(const QDateTime &until)
    {
        if (!this->selectedRule())
        {
            return;
        }
        auto next = this->state_.rules;
        next[static_cast<size_t>(this->rules_->currentRow())].snoozedUntil =
            until.toUTC();
        this->saveRules(std::move(next));
    }

    void reloadRules()
    {
        const int selected = this->rules_->currentRow();
        const auto now = QDateTime::currentDateTimeUtc();
        qint64 nextWake = 0;
        this->ruleWakeup_->stop();
        this->rules_->clear();
        for (const auto &rule : this->state_.rules)
        {
            auto text =
                QStringLiteral("%1 · %2").arg(rule.name, eventName(rule.event));
            if (!rule.enabled)
            {
                text += QStringLiteral(" (paused)");
            }
            else if (rule.isSnoozed(now))
            {
                text += QStringLiteral(" (snoozed until %1)")
                            .arg(QLocale().toString(rule.snoozedUntil.toLocalTime(),
                                                     QLocale::ShortFormat));
                const auto remaining = now.msecsTo(rule.snoozedUntil);
                nextWake = nextWake == 0 ? remaining : std::min(nextWake, remaining);
            }
            new QListWidgetItem(accentIcon(rule.accent), text, this->rules_);
        }
        if (nextWake > 0)
        {
            // Limit the timer even if a rule file contains a far-future date.
            this->ruleWakeup_->start(static_cast<int>(std::min<qint64>(nextWake, 86'399'900) + 100));
        }
        if (this->rules_->count() > 0)
        {
            this->rules_->setCurrentRow(
                std::clamp(selected, 0, this->rules_->count() - 1));
        }
    }

    void saveRules(std::vector<InboxRule> rules)
    {
        if (!this->state_.store(std::move(rules)))
        {
            this->status_->setText(
                QStringLiteral("Could not save your inbox rules."));
            return;
        }
        this->reloadRules();
        this->updateStatus();
    }

    void updateStatus()
    {
        if (!this->state_.error.isEmpty())
        {
            this->status_->setText(this->state_.error);
        }
        else if (!this->state_.entryError.isEmpty())
        {
            this->status_->setText(this->state_.entryError);
        }
        else if (this->state_.entrySaveFailed)
        {
            this->status_->setText(QStringLiteral("Could not save your unread inbox."));
        }
        else if (!this->state_.hasEnabledRule && this->state_.entries.empty())
        {
            this->status_->setText(QStringLiteral(
                "Add or enable a rule to begin collecting matches."));
        }
        else
        {
            const auto unread = std::ranges::count_if(this->state_.entries, &Entry::unread);
            this->status_->setText(QStringLiteral("%1 unread")
                                       .arg(unread));
        }
    }

    InboxState &state_;
    ChatterLabels labels_;
    QLineEdit *search_{};
    QCheckBox *unreadOnly_{};
    QTimer *ruleWakeup_{};
    QListWidget *entries_{};
    QListWidget *rules_{};
    QPlainTextEdit *details_{};
    QLabel *status_{};
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace

void showChatCatchUp(Split *split)
{
    if (split == nullptr)
    {
        return;
    }
    static const QString dialogName = QStringLiteral("MuggyCatchUpDialog");
    auto *dialog =
        split->findChild<QDialog *>(dialogName, Qt::FindDirectChildrenOnly);
    if (dialog == nullptr)
    {
        dialog = new CatchUpDialog(split);
        dialog->setObjectName(dialogName);
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void showPersonalInbox(QWidget *parent)
{
    static QPointer<PersonalInboxDialog> dialog;
    if (!dialog)
    {
        dialog = new PersonalInboxDialog(parent == nullptr ? nullptr
                                                           : parent->window());
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void showGroupCatchUp(QWidget *parent)
{
    static QPointer<GroupCatchUpDialog> dialog;
    if (!dialog)
    {
        dialog = new GroupCatchUpDialog(parent ? parent->window() : nullptr);
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void observePersonalInbox(Split *split, const MessagePtr &message,
                          std::optional<MessageFlags> overridingFlags)
{
    if (split == nullptr || !message)
    {
        return;
    }
    auto &state = inbox();
    if (!state.hasEnabledRule ||
        !canCapture(*message, overridingFlags.value_or(message->flags)))
    {
        return;
    }
    const auto now = state.hasSnoozedRule ? QDateTime::currentDateTimeUtc()
                                          : QDateTime{};
    if (state.hasSnoozedRule &&
        std::ranges::none_of(state.rules, [&now](const InboxRule &rule) {
            return rule.enabled && !rule.isSnoozed(now);
        }))
    {
        return;
    }
    auto candidate = split->getChannelView().publicMessageForTools(*message);
    if (!candidate)
    {
        return;
    }
    const auto events =
        classify(*message, overridingFlags.value_or(message->flags),
                 state.wantsMentions);
    QStringList reasons;
    QColor accent;
    for (const auto &rule : state.rules)
    {
        if (matches(rule, *candidate, events, now))
        {
            reasons.append(rule.name);
            if (!accent.isValid() && rule.accent.isValid())
            {
                accent = rule.accent;
            }
        }
    }
    if (reasons.isEmpty() ||
        std::ranges::any_of(state.entries, [&](const auto &entry) {
            return sameMessage(entry, *candidate, message);
        }))
    {
        return;
    }
    state.entries.push_front({std::move(*candidate),
                              reasons.join(QStringLiteral(", ")), message,
                              split, true, accent});
    if (state.entries.size() > MAX_INBOX_ENTRIES)
    {
        state.entries.pop_back();
    }
    state.scheduleEntrySave();
    state.entryAdded.invoke();
}

}  // namespace chatterino
