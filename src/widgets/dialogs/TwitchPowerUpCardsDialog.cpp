// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/TwitchPowerUpCardsDialog.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/Message.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchChatEvent.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/splits/Split.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace chatterino {
namespace {

class PowerUpCardsDialog final : public QDialog
{
public:
    PowerUpCardsDialog(Split &split, std::shared_ptr<TwitchChannel> channel,
                       QString selectedId)
        : QDialog(&split)
        , channel_(std::move(channel))
        , selectedId_(std::move(selectedId))
    {
        this->setWindowTitle(QStringLiteral("Twitch Power-up cards"));
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setMinimumWidth(300);
        this->resize(420, 360);
        auto *layout = new QVBoxLayout(this);
        this->status_ = new QLabel(this);
        this->status_->setWordWrap(true);
        layout->addWidget(this->status_);
        this->cards_ = new QListWidget(this);
        this->cards_->setAccessibleName(QStringLiteral("Recent Power-ups"));
        layout->addWidget(this->cards_, 1);
        this->details_ = new QLabel(this);
        this->details_->setTextFormat(Qt::PlainText);
        this->details_->setWordWrap(true);
        layout->addWidget(this->details_);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        this->account_ =
            buttons->addButton(QStringLiteral("Open Twitch accounts…"),
                               QDialogButtonBox::ActionRole);
        this->handled_ = buttons->addButton(QStringLiteral("Mark handled"),
                                            QDialogButtonBox::ActionRole);
        layout->addWidget(buttons);

        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(this->account_, &QPushButton::clicked, this, [] {
            SettingsDialog::showDialog(SettingsDialogPreference::Accounts);
        });
        connect(this->handled_, &QPushButton::clicked, this, [this] {
            this->channel_->markCustomPowerUpHandled(this->selectedId_);
            this->refresh();
        });
        connect(this->cards_, &QListWidget::currentItemChanged, this,
                [this](QListWidgetItem *item) {
                    this->selectedId_ =
                        item ? item->data(Qt::UserRole).toString() : QString{};
                    this->showSelected();
                });
        this->connections_.managedConnect(
            this->channel_->messageAppended,
            [this](const MessagePtr &msg, auto) {
                if (msg->flags.has(MessageFlag::CustomPowerUp))
                {
                    this->refresh();
                }
            });
        auto &accountManager = getApp()->getAccounts()->twitch;
        this->connections_.managedConnect(accountManager.currentUserChanged,
                                          [this] {
                                              this->refresh();
                                          });
        this->connections_.managedConnect(accountManager.loginRestored, [this] {
            this->refresh();
        });
        this->connections_.managedConnect(accountManager.loginExpired, [this] {
            this->refresh();
        });
        this->refresh();
    }

private:
    void refresh()
    {
        const bool allowed = this->channel_->canReadCustomPowerUps();
        this->cards_->setVisible(allowed);
        this->details_->setVisible(allowed);
        this->handled_->setVisible(allowed);
        this->account_->setVisible(!allowed);
        const auto desiredId = this->selectedId_;
        this->cards_->clear();
        if (!allowed)
        {
            this->status_->setText(
                this->channel_->isOwnTwitchRoom()
                    ? QStringLiteral("Your Twitch account needs Bits read "
                                     "access to receive Custom Power-up cards.")
                    : QStringLiteral(
                          "Open your own Twitch chat while signed in to see "
                          "your channel’s Power-up cards."));
            this->details_->clear();
            return;
        }

        const auto messages = this->channel_->getMessageSnapshot();
        for (auto it = messages.rbegin();
             it != messages.rend() && this->cards_->count() < 80; ++it)
        {
            const auto &message = **it;
            const auto &event = message.twitchChatEvent;
            if (!message.flags.has(MessageFlag::CustomPowerUp) || !event ||
                event->ownerId != this->channel_->roomId())
            {
                continue;
            }
            auto label =
                QStringLiteral("%1 · %2").arg(event->title, event->viewer);
            if (event->kind == TwitchChatEventKind::HandledPowerUp)
            {
                label.prepend(QStringLiteral("Handled · "));
            }
            auto *item = new QListWidgetItem(label, this->cards_);
            item->setData(Qt::UserRole, message.id);
            if (message.id == desiredId)
            {
                this->cards_->setCurrentItem(item);
            }
        }
        if (!this->cards_->currentItem())
        {
            this->cards_->setCurrentRow(0);
        }
        this->status_->setText(
            this->cards_->count() > 0
                ? QStringLiteral(
                      "Mark a card handled after responding to it on stream.")
                : QStringLiteral("New Custom Power-up redemptions appear here "
                                 "and in chat."));
        this->showSelected();
    }

    void showSelected()
    {
        const auto message =
            this->channel_->canReadCustomPowerUps() &&
                    !this->selectedId_.isEmpty()
                ? this->channel_->findMessageByID(this->selectedId_)
                : nullptr;
        const auto annotation = message ? message->twitchChatEvent : nullptr;
        this->handled_->setEnabled(
            annotation && annotation->kind == TwitchChatEventKind::PowerUp);
        this->details_->setText(
            !annotation ? QString{}
            : annotation->text.isEmpty()
                ? QStringLiteral("This Power-up includes no viewer text.")
                : annotation->text);
    }

    std::shared_ptr<TwitchChannel> channel_;
    QString selectedId_;
    QLabel *status_{};
    QLabel *details_{};
    QListWidget *cards_{};
    QPushButton *account_{};
    QPushButton *handled_{};
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace

void showTwitchPowerUpCards(Split &split, const QString &messageId)
{
    if (auto channel =
            std::dynamic_pointer_cast<TwitchChannel>(split.getChannel()))
    {
        (new PowerUpCardsDialog(split, std::move(channel), messageId))->open();
    }
}

}  // namespace chatterino
