// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/splits/SplitChatStatus.hpp"

#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/Clipboard.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/splits/Split.hpp"

#include <QCursor>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>
#include <QToolTip>

namespace chatterino {
namespace {

using Connection = TwitchChannel::ChatConnection;
using Service = TwitchChannel::ChatService;

bool canRetry(Service state)
{
    return state == Service::Failed || state == Service::Partial;
}

QString connectionText(Connection state)
{
    switch (state)
    {
        case Connection::Connected:
            return QStringLiteral("Live chat connected");
        case Connection::Reconnecting:
            return QStringLiteral("Reconnecting to live chat…");
        case Connection::Joining:
            return QStringLiteral("Joining live chat…");
    }
    return {};
}

QString serviceText(Service state)
{
    switch (state)
    {
        case Service::Idle:
            return QStringLiteral("Waiting");
        case Service::Loading:
            return QStringLiteral("Loading…");
        case Service::Ready:
            return QStringLiteral("Loaded");
        case Service::Partial:
            return QStringLiteral("May be incomplete");
        case Service::Failed:
            return QStringLiteral("Unavailable");
        case Service::SignIn:
            return QStringLiteral("Twitch sign-in needed");
    }
    return {};
}

QString recoveredText(size_t count)
{
    return count == 1 ? QStringLiteral("1 message recovered")
                      : QStringLiteral("%1 messages recovered").arg(count);
}

}  // namespace

SplitChatStatus::SplitChatStatus(Split &split)
    : BaseWidget(&split)
    , split_(split)
    , label_(new QLabel(this))
    , action_(new QPushButton(this))
{
    this->setObjectName(QStringLiteral("splitChatStatus"));
    this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    this->setAutoFillBackground(true);
    this->label_->setTextFormat(Qt::PlainText);
    this->label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    this->label_->installEventFilter(this);
    this->action_->setObjectName(QStringLiteral("splitChatStatusAction"));
    this->action_->setAutoDefault(false);
    this->action_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    auto *dismiss = new QToolButton(this);
    dismiss->setText(QStringLiteral("×"));
    dismiss->setAccessibleName(QStringLiteral("Dismiss chat status"));
    dismiss->setToolTip(QStringLiteral("Dismiss. Still available in the split menu."));

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 2, 4, 2);
    layout->setSpacing(5);
    layout->addWidget(this->label_, 1);
    layout->addWidget(this->action_);
    layout->addWidget(dismiss);
    this->hide();
    this->themeChangedEvent();

    QObject::connect(dismiss, &QToolButton::clicked, this, [this] {
        if (this->notice_ != Notice::None)
        {
            this->dismissedRevisions_[static_cast<size_t>(this->notice_)] =
                this->noticeRevision_;
            this->refresh();
        }
    });
    QObject::connect(this->action_, &QPushButton::clicked, this, [this] {
        if (auto channel = this->channel_.lock())
        {
            switch (this->notice_)
            {
                case Notice::History:
                    channel->retryMessageHistory();
                    break;
                case Notice::Badges:
                    channel->retryChannelBadges();
                    break;
                case Notice::Recovery:
                    this->viewRecoveredMessages();
                    break;
                case Notice::None:
                    break;
            }
        }
    });
    getSettings()->loadTwitchMessageHistoryOnConnect.connect(
        [this] { this->refresh(); }, this->settingsConnections_, false);
}

void SplitChatStatus::themeChangedEvent()
{
    auto palette = this->palette();
    palette.setColor(QPalette::Window, this->theme->splits.header.background);
    palette.setColor(QPalette::WindowText, this->theme->splits.header.text);
    this->setPalette(palette);
}

bool SplitChatStatus::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == this->label_ && event->type() == QEvent::Resize)
    {
        this->updateLabel();
    }
    return BaseWidget::eventFilter(watched, event);
}

void SplitChatStatus::updateLabel()
{
    this->label_->setText(this->label_->fontMetrics().elidedText(
        this->statusText_, Qt::ElideRight, this->label_->width()));
}

void SplitChatStatus::setChannel(const std::shared_ptr<Channel> &channel)
{
    auto twitch = std::dynamic_pointer_cast<TwitchChannel>(channel);
    if (twitch && (twitch->isEmpty() || twitch->getType() != Channel::Type::Twitch))
    {
        twitch.reset();
    }
    if (this->channel_.lock() != twitch)
    {
        this->channelConnections_.clear();
        this->channel_ = twitch;
        this->notice_ = Notice::None;
        this->dismissedRevisions_.fill(0);
        if (twitch)
        {
            this->channelConnections_.managedConnect(
                twitch->chatStatusChanged, [this] { this->refresh(); });
        }
    }
    this->refresh();
}

void SplitChatStatus::refresh()
{
    const auto channel = this->channel_.lock();
    if (channel)
    {
        const auto &status = channel->chatStatus();
        const auto visible = [this](Notice notice, std::uint64_t revision) {
            return revision != this->dismissedRevisions_[static_cast<size_t>(notice)];
        };
        if (getSettings()->loadTwitchMessageHistoryOnConnect &&
            visible(Notice::History, status.history.revision))
        {
            if (canRetry(status.history.state))
            {
                this->present(
                    Notice::History, status.history.revision,
                    status.history.state == Service::Partial
                        ? QStringLiteral("Some history may be missing")
                        : QStringLiteral("History unavailable"),
                    QStringLiteral("Retry"), QStringLiteral("Retry message history"));
                return;
            }
            if (this->notice_ == Notice::History &&
                status.history.state == Service::Loading)
            {
                this->present(Notice::History, status.history.revision,
                              QStringLiteral("Retrying history…"),
                              QStringLiteral("Retry"),
                              QStringLiteral("Retry message history"), true);
                return;
            }
        }
        if (visible(Notice::Badges, status.badges.revision))
        {
            if (status.badges.state == Service::Failed)
            {
                this->present(Notice::Badges, status.badges.revision,
                              QStringLiteral("Channel badges unavailable"),
                              QStringLiteral("Retry"),
                              QStringLiteral("Retry channel badges"));
                return;
            }
            if (this->notice_ == Notice::Badges &&
                status.badges.state == Service::Loading)
            {
                this->present(Notice::Badges, status.badges.revision,
                              QStringLiteral("Retrying channel badges…"),
                              QStringLiteral("Retry"),
                              QStringLiteral("Retry channel badges"), true);
                return;
            }
        }
        if (status.recoveredMessages > 0 &&
            visible(Notice::Recovery, status.recoveryRevision))
        {
            this->present(Notice::Recovery, status.recoveryRevision,
                          recoveredText(status.recoveredMessages),
                          QStringLiteral("View"),
                          QStringLiteral("View the first recovered message"));
            return;
        }
    }

    this->notice_ = Notice::None;
    this->hide();
}

void SplitChatStatus::present(Notice notice, std::uint64_t revision,
                              const QString &text, const QString &action,
                              const QString &actionDescription, bool busy)
{
    this->notice_ = notice;
    this->noticeRevision_ = revision;
    this->statusText_ = text;
    this->label_->setAccessibleName(text);
    this->label_->setToolTip(text);
    this->action_->setText(action);
    this->action_->setAccessibleName(actionDescription);
    this->action_->setToolTip(actionDescription);
    this->action_->setDisabled(busy);
    this->show();
    this->updateLabel();
}

void SplitChatStatus::viewRecoveredMessages()
{
    const auto channel = this->channel_.lock();
    if (!channel || channel->chatStatus().firstRecoveredMessage.isEmpty())
    {
        return;
    }
    if (!this->split_.getChannelView().scrollToMessageId(
            channel->chatStatus().firstRecoveredMessage))
    {
        QToolTip::showText(
            QCursor::pos(),
            QStringLiteral("The first recovered message is outside this view."),
            &this->split_);
    }
}

void SplitChatStatus::addToMenu(QMenu &parent)
{
    if (this->channel_.expired())
    {
        return;
    }
    auto *menu = parent.addMenu(QStringLiteral("Chat status"));
    menu->setToolTipsVisible(true);
    menu->addAction(QStringLiteral("Chat status"))->setEnabled(false);
    QObject::connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        const auto channel = this->channel_.lock();
        if (!channel)
        {
            return;
        }
        const auto &status = channel->chatStatus();
        const auto room = QStringLiteral("#%1 · %2")
                              .arg(channel->getName(), connectionText(status.connection));
        menu->addAction(room)->setEnabled(false);
        menu->addSeparator();

        const bool historyEnabled = getSettings()->loadTwitchMessageHistoryOnConnect;
        const auto history = historyEnabled ? serviceText(status.history.state)
                                            : QStringLiteral("Off in Settings");
        menu->addAction(QStringLiteral("Recent history · %1").arg(history))
            ->setEnabled(false);
        const auto weak = this->channel_;
        if (historyEnabled && canRetry(status.history.state))
        {
            menu->addAction(QStringLiteral("Retry message history"), this, [this, weak] {
                if (auto channel = weak.lock(); channel && this->channel_.lock() == channel)
                {
                    channel->retryMessageHistory();
                }
            });
            menu->addAction(QStringLiteral("Copy history failure details"), this,
                            [this, weak] {
                if (auto channel = weak.lock(); channel && this->channel_.lock() == channel)
                {
                    const auto state = channel->chatStatus().history.state;
                    if (canRetry(state))
                    {
                        copyMuggyRinoIssueDetails(
                            state == Service::Partial ? MuggyRinoIssue::HistoryIncomplete
                                                      : MuggyRinoIssue::HistoryUnavailable);
                        QToolTip::showText(QCursor::pos(), QStringLiteral("Details copied"), this);
                    }
                }
            });
        }
        menu->addAction(QStringLiteral("Channel badges · %1").arg(
                            serviceText(status.badges.state)))
            ->setEnabled(false);
        if (canRetry(status.badges.state))
        {
            menu->addAction(QStringLiteral("Retry channel badges"), this, [this, weak] {
                if (auto channel = weak.lock(); channel && this->channel_.lock() == channel)
                {
                    channel->retryChannelBadges();
                }
            });
        }
        else if (status.badges.state == Service::SignIn)
        {
            menu->addAction(QStringLiteral("Open Twitch Accounts…"), this, [] {
                SettingsDialog::showDialog(SettingsDialogPreference::Accounts);
            });
        }
        if (status.recoveredMessages > 0)
        {
            menu->addSeparator();
            menu->addAction(recoveredText(status.recoveredMessages))->setEnabled(false);
            menu->addAction(QStringLiteral("View recovered messages"),
                            this, &SplitChatStatus::viewRecoveredMessages);
        }
    });
}

}  // namespace chatterino
