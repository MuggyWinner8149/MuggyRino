// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/RoomReviewDialog.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/twitch/api/TwitchGql.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "widgets/dialogs/CrossBanDialog.hpp"
#include "widgets/dialogs/MoltorinoDialogTheme.hpp"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QLockFile>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>
#include <vector>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

constexpr qsizetype MAX_FILE_BYTES = 1024 * 1024;
constexpr size_t MAX_CASES = 40;
constexpr qsizetype MAX_CONTEXT_ROWS = 8;

struct ReviewCase {
    QString id;
    SavedMessage message;
    QString twitchUserId;
    QStringList before;
    QStringList after;
    QString note;
    QString roomAccountId;
    QStringList rooms;
};

QStringList boundedContext(const QStringList &lines)
{
    QStringList result;
    for (const auto &line : lines)
    {
        if (result.size() >= MAX_CONTEXT_ROWS)
        {
            break;
        }
        result.push_back(line.left(600));
    }
    return result;
}

bool twitchId(const QString &id)
{
    static const QRegularExpression pattern(u"^[0-9]{1,32}$"_s);
    return pattern.match(id).hasMatch();
}

bool twitchLogin(const QString &login)
{
    static const QRegularExpression pattern(u"^[a-zA-Z0-9_]{1,25}$"_s);
    return pattern.match(login).hasMatch();
}

QString queuePath(const QString &directory)
{
    return !directory.isEmpty() && QDir(directory).exists()
               ? QDir(directory).filePath(u"room-review-queue.json"_s)
               : QString{};
}

QString caseLabel(const ReviewCase &caseItem)
{
    return u"%1 · %2 · %3"_s.arg(caseItem.message.platform,
                                 caseItem.message.channel,
                                 caseItem.message.author);
}

std::optional<QStringList> readStrings(const QJsonValue &value, qsizetype limit,
                                       qsizetype maxLength)
{
    if (!value.isArray() || value.toArray().size() > limit)
    {
        return std::nullopt;
    }
    QStringList result;
    for (const auto &line : value.toArray())
    {
        if (!line.isString() || line.toString().size() > maxLength)
        {
            return std::nullopt;
        }
        result.push_back(line.toString());
    }
    return result;
}

std::optional<ReviewCase> decodeCase(const QJsonObject &row)
{
    ReviewCase item;
    item.id = row.value("id"_L1).toString();
    item.message.platform = row.value("platform"_L1).toString();
    item.message.channel = row.value("channel"_L1).toString();
    item.message.author = row.value("author"_L1).toString();
    item.message.text = row.value("text"_L1).toString();
    item.message.messageId = row.value("messageId"_L1).toString();
    item.message.sentAt = QDateTime::fromString(row.value("time"_L1).toString(),
                                                Qt::ISODateWithMs);
    item.twitchUserId = row.value("twitchUserId"_L1).toString();
    item.note = row.value("note"_L1).toString();
    item.roomAccountId = row.value("roomAccountId"_L1).toString();
    const auto before =
        readStrings(row.value("before"_L1), MAX_CONTEXT_ROWS, 600);
    const auto after =
        readStrings(row.value("after"_L1), MAX_CONTEXT_ROWS, 600);
    const auto rooms = readStrings(row.value("rooms"_L1), 1000, 32);
    if (QUuid(item.id).isNull() || item.message.platform.isEmpty() ||
        item.message.platform.size() > 32 || item.message.channel.isEmpty() ||
        item.message.channel.size() > 512 || item.message.author.isEmpty() ||
        item.message.author.size() > 256 || item.message.text.isEmpty() ||
        item.message.text.size() > 8192 ||
        item.message.messageId.size() > 256 ||
        (!item.twitchUserId.isEmpty() && !twitchId(item.twitchUserId)) ||
        (!item.roomAccountId.isEmpty() && !twitchId(item.roomAccountId)) ||
        item.note.size() > 1500 || !before || !after || !rooms ||
        !std::ranges::all_of(*rooms, twitchId))
    {
        return std::nullopt;
    }
    item.before = *before;
    item.after = *after;
    item.rooms = *rooms;
    return item;
}

QJsonObject encodeCase(const ReviewCase &item)
{
    return {
        {"id"_L1, item.id},
        {"platform"_L1, item.message.platform},
        {"channel"_L1, item.message.channel},
        {"author"_L1, item.message.author},
        {"text"_L1, item.message.text},
        {"messageId"_L1, item.message.messageId},
        {"time"_L1, item.message.sentAt.toUTC().toString(Qt::ISODateWithMs)},
        {"twitchUserId"_L1, item.twitchUserId},
        {"before"_L1, QJsonArray::fromStringList(item.before)},
        {"after"_L1, QJsonArray::fromStringList(item.after)},
        {"note"_L1, item.note},
        {"roomAccountId"_L1, item.roomAccountId},
        {"rooms"_L1, QJsonArray::fromStringList(item.rooms)}};
}

ExpectedStr<QByteArray> readQueueFile(const QString &path)
{
    if (path.isEmpty())
    {
        return makeUnexpected(
            u"The MuggyRino profile folder is unavailable."_s);
    }
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            u"The review queue requires a regular profile file."_s);
    }
    if (!info.exists())
    {
        return QByteArray{};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return makeUnexpected(u"Could not read the review queue."_s);
    }
    auto bytes = file.read(MAX_FILE_BYTES + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > MAX_FILE_BYTES ||
        !file.atEnd())
    {
        return makeUnexpected(
            u"Could not read the review queue within its size limit."_s);
    }
    return bytes;
}

QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    auto policy = label->sizePolicy();
    policy.setHorizontalPolicy(QSizePolicy::Ignored);
    label->setSizePolicy(policy);
    return label;
}

MoltorinoAuthToken selectedAccount()
{
    if (getApp()->getArgs().safeMode)
    {
        return {};
    }
    const auto current = getApp()->getAccounts()->twitch.getCurrent();
    if (!current || current->isAnon() || !twitchId(current->getUserId()))
    {
        return {};
    }
    auto auth = MoltorinoAuth::resolveSelectedUserToken();
    return auth.userId == current->getUserId() && twitchLogin(auth.login)
               ? std::move(auth)
               : MoltorinoAuthToken{};
}

QVector<MoltorinoAuthChannel> availableRooms(const MoltorinoAuthToken &auth)
{
    if (!auth.hasToken() || auth.legacy)
    {
        return {};
    }
    const auto accounts = MoltorinoAuth::accounts();
    const auto account =
        std::ranges::find_if(accounts, [&auth](const auto &candidate) {
            return candidate.enabled && candidate.valid &&
                   candidate.userId == auth.userId &&
                   candidate.token.trimmed() == auth.token.trimmed();
        });
    if (account == accounts.end())
    {
        return {};
    }
    auto rooms = account->moderatedChannels;
    rooms.push_back({account->userId, account->login, account->displayName});

    QSet<QString> seen;
    rooms.removeIf([&seen](const auto &room) {
        if (!twitchId(room.id) || !twitchLogin(room.login) ||
            seen.contains(room.id))
        {
            return true;
        }
        seen.insert(room.id);
        return false;
    });
    std::ranges::sort(rooms, [](const auto &a, const auto &b) {
        return QString::compare(a.login, b.login, Qt::CaseInsensitive) < 0;
    });
    return rooms;
}

class RoomReviewDialog final : public QDialog
{
public:
    explicit RoomReviewDialog(QWidget *parent);
    void startCase(SavedMessage message, QStringList before, QStringList after,
                   QString twitchUserId);

private:
    void rebuildCases(const QString &selected = {});
    void displayCase();
    void refreshRooms(bool keepChecks);
    void updateButtons();
    void saveCase();
    void removeCase();
    void openActionReview();
    bool writeCases(const std::vector<ReviewCase> &cases);
    QStringList checkedRooms() const;

    QString path_;
    QByteArray initialBytes_;
    QString loadError_;
    std::vector<ReviewCase> saved_;
    std::optional<ReviewCase> draft_;
    std::optional<ReviewCase> current_;
    QVector<MoltorinoAuthChannel> availableRooms_;
    QString displayedAccountId_;

    QComboBox *cases_{};
    QLabel *source_{};
    QPlainTextEdit *context_{};
    QLineEdit *note_{};
    QLabel *account_{};
    QTreeWidget *rooms_{};
    QComboBox *action_{};
    QLabel *status_{};
    QPushButton *save_{};
    QPushButton *remove_{};
    QPushButton *review_{};
    bool lookupPending_ = false;
    pajlada::Signals::SignalHolder accountConnections_;
};

RoomReviewDialog::RoomReviewDialog(QWidget *parent)
    : QDialog(parent)
    , path_(queuePath(getApp()->getPaths().miscDirectory))
{
    this->setAttribute(Qt::WA_DeleteOnClose);
    this->setWindowTitle(u"Cross-room review queue"_s);
    this->resize(620, 640);

    auto *layout = new QVBoxLayout(this);
    this->cases_ = new QComboBox(this);
    this->cases_->setObjectName(u"RoomReviewCases"_s);
    this->cases_->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    this->cases_->setMinimumContentsLength(8);
    this->cases_->setAccessibleName(u"Review cases"_s);
    layout->addWidget(this->cases_);

    this->source_ = plainLabel({}, this);
    this->source_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(this->source_);
    this->context_ = new QPlainTextEdit(this);
    this->context_->setObjectName(u"RoomReviewContext"_s);
    this->context_->setReadOnly(true);
    this->context_->setAccessibleName(u"Original message and nearby context"_s);
    layout->addWidget(this->context_, 2);

    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    this->note_ = new QLineEdit(this);
    this->note_->setObjectName(u"RoomReviewNote"_s);
    this->note_->setMaxLength(1500);
    this->note_->setPlaceholderText(u"Optional context for your own review"_s);
    form->addRow(u"Private note"_s, this->note_);
    this->action_ = new QComboBox(this);
    this->action_->addItems({u"Choose an action"_s, u"Ban"_s, u"Unban"_s});
    form->addRow(u"Action"_s, this->action_);
    layout->addLayout(form);

    this->account_ = plainLabel({}, this);
    auto *refresh = new QPushButton(u"Reload rooms"_s, this);
    refresh->setToolTip(u"Reload room access saved under Authentication."_s);
    layout->addWidget(this->account_);
    layout->addWidget(refresh, 0, Qt::AlignRight);

    this->rooms_ = new QTreeWidget(this);
    this->rooms_->setObjectName(u"RoomReviewRooms"_s);
    this->rooms_->setAccessibleName(u"Rooms available for review"_s);
    this->rooms_->setHeaderLabels({u"Room"_s, u"Access"_s});
    this->rooms_->setSelectionMode(QAbstractItemView::NoSelection);
    this->rooms_->setRootIsDecorated(false);
    this->rooms_->setAlternatingRowColors(true);
    this->rooms_->header()->setStretchLastSection(false);
    this->rooms_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    this->rooms_->header()->setSectionResizeMode(1,
                                                 QHeaderView::ResizeToContents);
    layout->addWidget(this->rooms_, 2);

    this->status_ = plainLabel({}, this);
    layout->addWidget(this->status_);
    auto *buttons = new QGridLayout;
    this->save_ = new QPushButton(u"Save case"_s, this);
    this->remove_ = new QPushButton(u"Remove"_s, this);
    this->remove_->setAccessibleName(u"Remove saved case"_s);
    this->remove_->setToolTip(u"Remove the selected case from this profile."_s);
    this->review_ = new QPushButton(u"Review…"_s, this);
    this->review_->setAccessibleName(u"Review selected moderation action"_s);
    this->review_->setToolTip(
        u"Review the selected rooms and action before confirming."_s);
    auto *close = new QPushButton(u"Close"_s, this);
    this->save_->setObjectName(u"RoomReviewSave"_s);
    this->review_->setObjectName(u"RoomReviewAction"_s);
    buttons->addWidget(this->save_, 0, 0);
    buttons->addWidget(this->remove_, 0, 1);
    buttons->addWidget(this->review_, 1, 0);
    buttons->addWidget(close, 1, 1);
    buttons->setColumnStretch(0, 1);
    buttons->setColumnStretch(1, 1);
    layout->addLayout(buttons);
    this->save_->setAutoDefault(false);
    this->remove_->setAutoDefault(false);
    this->review_->setAutoDefault(false);
    refresh->setAutoDefault(false);
    close->setAutoDefault(false);

    const auto bytes = readQueueFile(this->path_);
    if (!bytes)
    {
        this->loadError_ = bytes.error();
    }
    else if (!bytes->isEmpty())
    {
        const auto document = QJsonDocument::fromJson(*bytes);
        const auto root = document.object();
        const auto entries = root.value("cases"_L1).toArray();
        if (!document.isObject() || root.value("version"_L1).toInt() != 1 ||
            !root.value("cases"_L1).isArray() ||
            entries.size() > qsizetype(MAX_CASES))
        {
            this->loadError_ =
                u"The review queue uses an invalid or unsupported format."_s;
        }
        else
        {
            QSet<QString> ids;
            for (const auto &entry : entries)
            {
                auto item = decodeCase(entry.toObject());
                if (!item || ids.contains(item->id))
                {
                    this->loadError_ =
                        u"The review queue contains an invalid case."_s;
                    this->saved_.clear();
                    break;
                }
                ids.insert(item->id);
                this->saved_.push_back(std::move(*item));
            }
        }
        this->initialBytes_ = *bytes;
    }

    connect(this->cases_, &QComboBox::currentIndexChanged, this, [this] {
        this->displayCase();
    });
    connect(this->action_, &QComboBox::currentIndexChanged, this, [this] {
        this->updateButtons();
    });
    connect(this->rooms_, &QTreeWidget::itemChanged, this, [this] {
        this->updateButtons();
    });
    connect(refresh, &QPushButton::clicked, this, [this] {
        this->refreshRooms(true);
    });
    connect(this->save_, &QPushButton::clicked, this, [this] {
        this->saveCase();
    });
    connect(this->remove_, &QPushButton::clicked, this, [this] {
        this->removeCase();
    });
    connect(this->review_, &QPushButton::clicked, this, [this] {
        this->openActionReview();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    if (!getApp()->getArgs().safeMode)
    {
        this->accountConnections_.managedConnect(
            getApp()->getAccounts()->twitch.currentUserChanged, [this] {
                this->refreshRooms(false);
            });
        getSettings()->moltorinoAuthAccounts.connect(
            [this] {
                this->refreshRooms(true);
            },
            this->accountConnections_, false);
    }
    installMoltorinoDialogTheme(this);
    this->rebuildCases();
}

void RoomReviewDialog::startCase(SavedMessage message, QStringList before,
                                 QStringList after, QString userId)
{
    message.text = message.text.left(8192);
    this->draft_ = ReviewCase{
        .id = QUuid::createUuid().toString(QUuid::WithoutBraces),
        .message = std::move(message),
        .twitchUserId = twitchId(userId) ? std::move(userId) : QString{},
        .before = boundedContext(before.sliced(
            std::max<qsizetype>(0, before.size() - MAX_CONTEXT_ROWS))),
        .after = boundedContext(after),
    };
    this->rebuildCases(this->draft_->id);
}

void RoomReviewDialog::rebuildCases(const QString &selected)
{
    const QSignalBlocker blocker(this->cases_);
    this->cases_->clear();
    if (this->draft_)
    {
        this->cases_->addItem(u"Draft · %1"_s.arg(caseLabel(*this->draft_)),
                              this->draft_->id);
    }
    for (const auto &entry : this->saved_)
    {
        this->cases_->addItem(caseLabel(entry), entry.id);
    }
    if (this->cases_->count() == 0)
    {
        this->cases_->addItem(u"No saved cases"_s);
    }
    if (const auto index = this->cases_->findData(selected); index >= 0)
    {
        this->cases_->setCurrentIndex(index);
    }
    this->displayCase();
}

void RoomReviewDialog::displayCase()
{
    const auto id = this->cases_->currentData().toString();
    const auto saved = std::ranges::find(this->saved_, id, &ReviewCase::id);
    this->current_.reset();
    if (this->draft_ && this->draft_->id == id)
    {
        this->current_ = this->draft_;
    }
    else if (saved != this->saved_.end())
    {
        this->current_ = *saved;
    }

    this->action_->setCurrentIndex(0);
    this->note_->setText(this->current_ ? this->current_->note : QString{});
    this->note_->setEnabled(this->current_.has_value());
    if (!this->current_)
    {
        this->source_->setText(
            u"Start a case from a public message’s context menu."_s);
        this->context_->clear();
    }
    else
    {
        const auto &item = *this->current_;
        const auto &message = item.message;
        this->source_->setText(u"Source · %1%2"_s.arg(
            caseLabel(item),
            message.sentAt.isValid()
                ? u" · %1"_s.arg(QLocale().toString(
                      message.sentAt.toLocalTime(), QLocale::ShortFormat))
                : QString{}));
        QStringList lines = item.before;
        lines.append(u"▸ %1: %2"_s.arg(message.author, message.text));
        lines.append(item.after);
        this->context_->setPlainText(lines.join(u'\n'));
    }
    this->status_->setText(
        this->loadError_.isEmpty()
            ? u"Cases and private notes are saved on this profile when you select Save case."_s
            : this->loadError_);
    this->refreshRooms(false);
}

QStringList RoomReviewDialog::checkedRooms() const
{
    QStringList ids;
    for (int row = 0; row < this->rooms_->topLevelItemCount(); ++row)
    {
        const auto *item = this->rooms_->topLevelItem(row);
        if (item->checkState(0) == Qt::Checked)
        {
            ids.push_back(item->data(0, Qt::UserRole).toString());
        }
    }
    return ids;
}

void RoomReviewDialog::refreshRooms(bool keepChecks)
{
    const auto auth =
        this->current_ && this->current_->message.platform == "Twitch"_L1
            ? selectedAccount()
            : MoltorinoAuthToken{};
    const auto checks =
        keepChecks && this->displayedAccountId_ == auth.userId
            ? this->checkedRooms()
        : this->current_ && this->current_->roomAccountId == auth.userId
            ? this->current_->rooms
            : QStringList{};
    this->displayedAccountId_ = auth.userId;
    const QSignalBlocker blocker(this->rooms_);
    this->rooms_->clear();
    this->availableRooms_.clear();
    const bool twitchCase =
        this->current_ && this->current_->message.platform == "Twitch"_L1;
    const bool hasTarget = twitchCase &&
                           twitchId(this->current_->twitchUserId) &&
                           twitchLogin(this->current_->message.author);
    if (hasTarget)
    {
        this->availableRooms_ = availableRooms(auth);
    }
    if (!this->current_)
    {
        this->account_->clear();
    }
    else if (!hasTarget)
    {
        this->account_->setText(
            u"Read only · This message has no verified Twitch author ID."_s);
    }
    else if (!auth.hasToken())
    {
        this->account_->setText(
            u"Read only · Sign in and save the selected Twitch account under Authentication."_s);
    }
    else
    {
        this->account_->setText(
            u"Acting as %1 · Saved room access"_s.arg(auth.login));
    }
    bool sourceIsKnown = false;
    for (const auto &room : this->availableRooms_)
    {
        const bool source =
            QString::compare(room.login, this->current_->message.channel,
                             Qt::CaseInsensitive) == 0;
        sourceIsKnown |= source;
        auto *row = new QTreeWidgetItem(
            this->rooms_, {source ? u"#%1 · source"_s.arg(room.login)
                                  : u"#%1"_s.arg(room.login),
                           room.id == auth.userId ? u"Broadcaster"_s
                                                  : u"Moderator · saved"_s});
        row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
        row->setData(0, Qt::UserRole, room.id);
        row->setCheckState(
            0, checks.contains(room.id) ? Qt::Checked : Qt::Unchecked);
    }
    if (this->current_ && !sourceIsKnown)
    {
        auto *row = new QTreeWidgetItem(
            this->rooms_,
            {u"%1 · source"_s.arg(this->current_->message.channel),
             twitchCase ? u"Access unknown"_s : u"Read only"_s});
        row->setFlags(row->flags() & ~Qt::ItemIsUserCheckable);
    }
    this->updateButtons();
}

void RoomReviewDialog::updateButtons()
{
    this->save_->setEnabled(this->current_.has_value() &&
                            this->loadError_.isEmpty());
    this->remove_->setEnabled(
        this->current_ && this->loadError_.isEmpty() &&
        std::ranges::find(this->saved_, this->current_->id, &ReviewCase::id) !=
            this->saved_.end());
    this->action_->setEnabled(!this->availableRooms_.isEmpty() &&
                              !this->lookupPending_);
    this->rooms_->setEnabled(!this->lookupPending_);
    this->review_->setEnabled(this->action_->isEnabled() &&
                              this->action_->currentIndex() > 0 &&
                              !this->checkedRooms().isEmpty());
}

bool RoomReviewDialog::writeCases(const std::vector<ReviewCase> &cases)
{
    QLockFile lock(this->path_ + u".lock"_s);
    const auto fail = [this](const QString &message) {
        this->status_->setText(message);
        return false;
    };
    if (!lock.tryLock(0))
    {
        return fail(u"The queue is busy. Try again in a moment."_s);
    }
    const auto current = readQueueFile(this->path_);
    if (!current || *current != this->initialBytes_)
    {
        return fail(
            u"The queue changed elsewhere. Close and reopen it to reload your cases."_s);
    }
    QJsonArray rows;
    for (const auto &entry : cases)
    {
        const auto row = encodeCase(entry);
        if (!decodeCase(row))
        {
            return fail(
                u"This case contains details that could not be saved."_s);
        }
        rows.push_back(row);
    }
    const auto bytes =
        QJsonDocument(QJsonObject{{"version"_L1, 1}, {"cases"_L1, rows}})
            .toJson(QJsonDocument::Compact);
    if (bytes.size() > MAX_FILE_BYTES)
    {
        return fail(
            u"The review queue is full. Remove a case and try again."_s);
    }
    QSaveFile file(this->path_);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return fail(u"Could not save the review queue."_s);
    }
    this->initialBytes_ = bytes;
    return true;
}

void RoomReviewDialog::saveCase()
{
    if (!this->current_ || !this->loadError_.isEmpty())
    {
        return;
    }
    auto item = *this->current_;
    item.note = this->note_->text().trimmed();
    const auto checked = this->checkedRooms();
    if (!this->availableRooms_.isEmpty() &&
        (item.roomAccountId == this->displayedAccountId_ || !checked.isEmpty()))
    {
        item.roomAccountId = this->displayedAccountId_;
        item.rooms = checked;
    }
    auto cases = this->saved_;
    const auto previous = std::ranges::find(cases, item.id, &ReviewCase::id);
    if (previous == cases.end())
    {
        if (cases.size() >= MAX_CASES)
        {
            this->status_->setText(
                u"The review queue is full. Remove a case and try again."_s);
            return;
        }
        cases.insert(cases.begin(), item);
    }
    else
    {
        *previous = item;
    }
    if (this->writeCases(cases))
    {
        this->saved_ = std::move(cases);
        if (this->draft_ && this->draft_->id == item.id)
        {
            this->draft_.reset();
        }
        this->rebuildCases(item.id);
        this->status_->setText(u"Case saved on this profile."_s);
    }
}

void RoomReviewDialog::removeCase()
{
    if (!this->current_ || !this->loadError_.isEmpty())
    {
        return;
    }
    auto *confirmation =
        new QMessageBox(QMessageBox::Question, u"Remove saved case?"_s,
                        caseLabel(*this->current_), QMessageBox::Cancel, this);
    confirmation->setAttribute(Qt::WA_DeleteOnClose);
    confirmation->setTextFormat(Qt::PlainText);
    auto *remove =
        confirmation->addButton(u"Remove case"_s, QMessageBox::DestructiveRole);
    confirmation->setEscapeButton(QMessageBox::Cancel);
    confirmation->setDefaultButton(QMessageBox::Cancel);
    connect(
        confirmation, &QDialog::finished, this,
        [this, confirmation, remove, id = this->current_->id] {
            if (confirmation->clickedButton() != remove)
            {
                return;
            }
            auto cases = this->saved_;
            if (std::erase_if(cases,
                              [&id](const auto &item) {
                                  return item.id == id;
                              }) != 0 &&
                this->writeCases(cases))
            {
                this->saved_ = std::move(cases);
                this->rebuildCases();
                this->status_->setText(u"Case removed from this profile."_s);
            }
        });
    confirmation->open();
}

void RoomReviewDialog::openActionReview()
{
    if (!this->current_ || !this->review_->isEnabled() ||
        getApp()->getArgs().safeMode)
    {
        return;
    }
    const auto auth = selectedAccount();
    if (!auth.hasToken() || auth.legacy ||
        auth.userId != this->displayedAccountId_)
    {
        this->refreshRooms(false);
        this->status_->setText(
            u"The acting account changed. Choose rooms again."_s);
        return;
    }

    auto rooms = availableRooms(auth);
    const auto chosen = this->checkedRooms();
    rooms.removeIf([&chosen](const auto &room) {
        return !chosen.contains(room.id);
    });
    const auto item = *this->current_;
    const auto action = this->action_->currentIndex() == 1
                            ? CrossChannelAction::Ban
                            : CrossChannelAction::Unban;
    if (rooms.isEmpty() || rooms.size() != chosen.size() ||
        item.message.platform != "Twitch"_L1 ||
        !twitchLogin(item.message.author) || !twitchId(item.twitchUserId))
    {
        this->refreshRooms(false);
        this->status_->setText(
            u"Room access changed, or the original author could not be verified."_s);
        return;
    }
    if (auth.userId == item.twitchUserId)
    {
        this->status_->setText(u"Choose a message from another account."_s);
        return;
    }

    const auto selectedAction =
        action == CrossChannelAction::Ban ? u"Ban"_s : u"Unban"_s;
    this->lookupPending_ = true;
    this->updateButtons();
    this->status_->setText(u"Checking %1 for %2 as %3…"_s.arg(
        item.message.author, selectedAction, auth.login));
    const QPointer<RoomReviewDialog> self(this);
    TwitchGql::getUserByLogin(
        item.message.author, auth.token,
        [self, item, auth, rooms, chosen, action](std::optional<GqlUser> user) {
            if (!self)
            {
                return;
            }
            self->lookupPending_ = false;
            self->updateButtons();
            if (!self->current_ || self->current_->id != item.id ||
                self->checkedRooms() != chosen ||
                self->action_->currentIndex() !=
                    (action == CrossChannelAction::Ban ? 1 : 2))
            {
                return;
            }
            if (!user || user->id != item.twitchUserId ||
                !twitchLogin(user->login))
            {
                self->status_->setText(
                    u"The current Twitch login does not match the message’s author. Open a fresh message to review this action."_s);
                return;
            }
            const auto currentAuth = selectedAccount();
            const auto currentRooms = availableRooms(currentAuth);
            if (currentAuth.userId != auth.userId ||
                currentAuth.token != auth.token ||
                !std::ranges::all_of(rooms, [&currentRooms](const auto &room) {
                    return std::ranges::any_of(
                        currentRooms, [&room](const auto &current) {
                            return current.id == room.id &&
                                   current.login == room.login;
                        });
                }))
            {
                self->refreshRooms(false);
                self->status_->setText(
                    u"The account or its room access changed. Choose rooms again."_s);
                return;
            }
            const auto source =
                std::ranges::find_if(rooms, [&item](const auto &room) {
                    return QString::compare(room.login, item.message.channel,
                                            Qt::CaseInsensitive) == 0;
                });
            auto *review = new CrossBanDialog(
                action, user->id, user->login, user->displayName, auth.login,
                auth.token, rooms,
                source == rooms.end() ? QString{} : source->id, {}, self);
            review->setWindowModality(Qt::WindowModal);
            review->show();
            self->status_->setText(
                u"Choose the final rooms in the action window. Check each room’s result there after confirming."_s);
        },
        [self, id = item.id](const QString &error) {
            if (self)
            {
                self->lookupPending_ = false;
                self->updateButtons();
                if (self->current_ && self->current_->id == id)
                {
                    self->status_->setText(MoltorinoAuth::normalizeAuthError(
                        u"checking the author for review"_s, error));
                }
            }
        });
}

}  // namespace

void showRoomReviewQueue(QWidget *parent, std::optional<SavedMessage> message,
                         QStringList before, QStringList after,
                         QString twitchUserId)
{
    static QPointer<RoomReviewDialog> dialog;
    if (!dialog)
    {
        dialog = new RoomReviewDialog(parent);
    }
    if (message)
    {
        dialog->startCase(std::move(*message), std::move(before),
                          std::move(after), std::move(twitchUserId));
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

}  // namespace chatterino
