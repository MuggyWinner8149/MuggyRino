// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/CrossChatTools.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/tiktok/TikTokChannel.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/youtube/YouTubeChannel.hpp"
#include "singletons/Settings.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/Theme.hpp"
#include "util/ChatterLabels.hpp"
#include "widgets/splits/Split.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {
namespace {

QStringList supportedPlatforms()
{
    return {QStringLiteral("Twitch"), QStringLiteral("Kick"),
            QStringLiteral("YouTube"), QStringLiteral("TikTok")};
}

QString platformName(Channel::Type type)
{
    switch (type)
    {
        case Channel::Type::Twitch: return QStringLiteral("Twitch");
        case Channel::Type::Kick: return QStringLiteral("Kick");
        case Channel::Type::YouTube: return QStringLiteral("YouTube");
        case Channel::Type::TikTok: return QStringLiteral("TikTok");
        default: return {};
    }
}

QDialog *makeDialog(QWidget *parent, const QString &title, int w, int h)
{
    auto *dialog = new QDialog(parent);
    dialog->setWindowTitle(title);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(w, h);
    const auto *theme = getTheme();
    auto palette = theme->palette;
    palette.setColor(QPalette::Window, theme->window.background);
    palette.setColor(QPalette::WindowText, theme->window.text);
    palette.setColor(QPalette::Base, theme->messages.backgrounds.regular);
    palette.setColor(QPalette::Text, theme->messages.textColors.regular);
    dialog->setPalette(palette);
    return dialog;
}

QLabel *textLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

void showDialog(QDialog &dialog)
{
    dialog.show();
    dialog.raise();
    dialog.activateWindow();
}

struct Availability {
    QString state;
    QString reason;
};

Availability sendAvailability(const Channel &channel)
{
    if (!channel.isWritable() || channel.isEmpty() || platformName(channel.getType()).isEmpty())
    {
        return {QStringLiteral("Unavailable"), QStringLiteral("Choose a regular chat destination first.")};
    }
    auto *accounts = getApp()->getAccounts();
    if (const auto *twitch = dynamic_cast<const TwitchChannel *>(&channel);
        twitch && twitch->isReadingAnonymously())
    {
        return {QStringLiteral("Read only"), QStringLiteral("This Twitch connection is reading anonymously.")};
    }
    if ((channel.isTwitchChannel() && accounts->twitch.getCurrent()->isAnon()) ||
        (channel.isKickChannel() && !accounts->kick.isLoggedIn()) ||
        (channel.isYouTubeChannel() && !accounts->youtube.isLoggedIn()) ||
        (channel.isTikTokChannel() && !accounts->tiktok.isLoggedIn()))
    {
        return {QStringLiteral("Sign-in needed"), QStringLiteral("Select a signed-in account for this platform in Settings → Accounts.")};
    }
    if (!channel.canSendMessage())
    {
        return {QStringLiteral("Unavailable"), QStringLiteral("The selected source has no writable chat connection right now.")};
    }
    return {QStringLiteral("Available to try"), QStringLiteral("The composer can attempt to send here. The platform still applies its room rules.")};
}

Availability moderatorAvailability(const Channel &channel,
                                   const Availability &sending)
{
    if (channel.getType() != Channel::Type::Twitch && !channel.isKickChannel() &&
        !channel.isYouTubeChannel())
    {
        return {QStringLiteral("Unavailable"), QStringLiteral("This destination does not expose moderator controls in MuggyRino.")};
    }
    if (sending.state == QStringLiteral("Read only") ||
        sending.state == QStringLiteral("Sign-in needed"))
    {
        return {sending.state, sending.reason};
    }
    if (channel.hasModRights())
    {
        return {QStringLiteral("Role detected"), QStringLiteral("The client sees a moderator or broadcaster role. Each action still depends on the platform’s permissions.")};
    }
    if (const auto *youtube = dynamic_cast<const YouTubeChannel *>(&channel);
        youtube && youtube->canUseModerationTools())
    {
        return {QStringLiteral("Role unconfirmed"), QStringLiteral("YouTube has not confirmed a moderator role for this account in this chat.")};
    }
    return {QStringLiteral("Role not detected"), QStringLiteral("MuggyRino has not detected a moderator or broadcaster role in this chat.")};
}

}  // namespace

void showChatterLabels(QWidget *parent, const QString &directory,
                       const QString &platform, const QString &author,
                       bool respectStreamerMode)
{
    if (respectStreamerMode && getApp()->getStreamerMode()->isEnabled())
    {
        return;
    }
    auto *dialog = makeDialog(parent, QStringLiteral("Personal Chatter Labels"), 615, 440);
    if (respectStreamerMode)
    {
        QObject::connect(getApp()->getStreamerMode(), &IStreamerMode::changed,
                         dialog, [dialog](bool enabled) {
                             if (enabled)
                             {
                                 dialog->close();
                             }
                         });
    }
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(textLabel(
        QStringLiteral("Give an account a private label. Use the same label for accounts you deliberately want to find together."),
        dialog));
    auto *entries = new QTreeWidget(dialog);
    entries->setAccessibleName(QStringLiteral("Labeled chatter accounts"));
    entries->setHeaderLabels({QStringLiteral("Label"), QStringLiteral("Platform"), QStringLiteral("Account")});
    entries->setRootIsDecorated(false);
    entries->setAlternatingRowColors(true);
    entries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    entries->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    entries->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(entries, 1);

    auto *form = new QFormLayout;
    auto *provider = new QComboBox(dialog);
    provider->addItems(supportedPlatforms());
    if (const auto index = provider->findText(platform); index >= 0)
    {
        provider->setCurrentIndex(index);
    }
    auto *account = new QLineEdit(author, dialog);
    account->setMaxLength(256);
    account->setAccessibleName(QStringLiteral("Chatter account name"));
    auto *name = new QLineEdit(dialog);
    name->setMaxLength(80);
    name->setAccessibleName(QStringLiteral("Private chatter label"));
    name->setPlaceholderText(QStringLiteral("Helpful with builds"));
    form->addRow(QStringLiteral("&Platform"), provider);
    form->addRow(QStringLiteral("&Account"), account);
    form->addRow(QStringLiteral("&Label"), name);
    layout->addLayout(form);
    auto *status = textLabel(QString{}, dialog);
    layout->addWidget(status);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *save = buttons->addButton(QStringLiteral("Save label"), QDialogButtonBox::ActionRole);
    auto *remove = buttons->addButton(QStringLiteral("Remove label"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    const auto activeValue = [provider, account, name] {
        return ChatterLabel{provider->currentText(), account->text().trimmed(), name->text()};
    };
    const auto reload = [=](bool fillName) {
        entries->clear();
        const auto labels = loadChatterLabels(directory);
        if (!labels)
        {
            status->setText(labels.error());
            save->setEnabled(false);
            remove->setEnabled(false);
            return;
        }
        const auto value = activeValue();
        const auto current = chatterLabelFor(*labels, value.platform, value.author);
        if (fillName)
        {
            name->setText(current);
        }
        for (const auto &record : *labels)
        {
            new QTreeWidgetItem(entries, {record.name, record.platform, record.author});
        }
        entries->sortItems(0, Qt::AscendingOrder);
        save->setEnabled(!value.author.isEmpty());
        remove->setEnabled(!current.isEmpty());
        status->setText(labels->isEmpty() ? QStringLiteral("There are no personal labels yet.")
                                          : QStringLiteral("%1 labeled accounts").arg(labels->size()));
    };
    QObject::connect(entries, &QTreeWidget::currentItemChanged, dialog, [=](QTreeWidgetItem *item) {
        if (!item)
        {
            return;
        }
        provider->setCurrentText(item->text(1));
        account->setText(item->text(2));
        name->setText(item->text(0));
        remove->setEnabled(true);
    });
    QObject::connect(provider, &QComboBox::activated, dialog, [reload] { reload(true); });
    QObject::connect(account, &QLineEdit::textChanged, dialog, [=] {
        save->setEnabled(!account->text().trimmed().isEmpty());
        remove->setEnabled(false);
    });
    QObject::connect(account, &QLineEdit::editingFinished, dialog, [=] {
        // Look up the selected account after edits, but keep any label the user typed.
        const auto labels = loadChatterLabels(directory);
        remove->setEnabled(labels && !chatterLabelFor(*labels, provider->currentText(), account->text()).isEmpty());
    });
    const auto apply = [=](bool clear) {
        if (!getSettings()->isSaveEnabled())
        {
            status->setText(QStringLiteral("Saving is disabled for this session."));
            return;
        }
        auto label = activeValue();
        if (!clear && label.name.simplified().isEmpty())
        {
            status->setText(QStringLiteral("Type a label, or choose Remove label."));
            return;
        }
        if (clear)
        {
            label.name.clear();
        }
        const auto result = setChatterLabel(directory, std::move(label));
        if (!result)
        {
            status->setText(result.error());
            return;
        }
        reload(true);
        status->setText(clear ? QStringLiteral("Label removed.") : QStringLiteral("Private label saved."));
    };
    QObject::connect(save, &QPushButton::clicked, dialog, [apply] { apply(false); });
    QObject::connect(remove, &QPushButton::clicked, dialog, [apply] { apply(true); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    reload(true);
    (author.isEmpty() ? account : name)->setFocus();
    showDialog(*dialog);
}

void showActionAvailability(Split *split)
{
    if (!split)
    {
        return;
    }
    auto *dialog = makeDialog(split, QStringLiteral("Action Availability"), 675, 365);
    auto *layout = new QVBoxLayout(dialog);
    auto *destination = textLabel({}, dialog);
    destination->setAccessibleName(QStringLiteral("Current chat destination"));
    layout->addWidget(destination);
    auto *actions = new QTreeWidget(dialog);
    actions->setAccessibleName(QStringLiteral("Actions for this split"));
    actions->setHeaderLabels({QStringLiteral("Action"), QStringLiteral("Availability"), QStringLiteral("Reason")});
    actions->setRootIsDecorated(false);
    actions->setAlternatingRowColors(true);
    actions->setWordWrap(true);
    actions->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    actions->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    actions->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(actions, 1);
    layout->addWidget(textLabel(QStringLiteral("Refresh after changing accounts or your Multi chat destination."), dialog));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *refresh = buttons->addButton(QStringLiteral("Refresh"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);

    const QPointer<Split> guarded(split);
    const auto update = [=] {
        actions->clear();
        const auto channel = guarded ? guarded->getSelectedChannel() : ChannelPtr{};
        if (!channel || channel->isEmpty())
        {
            destination->setText(QStringLiteral("No chat destination selected."));
            return;
        }
        const auto provider = platformName(channel->getType());
        destination->setText(provider.isEmpty()
                                 ? QStringLiteral("Current view · %1").arg(channel->getName())
                                 : QStringLiteral("Current destination · %1 · %2").arg(provider, channel->getName()));
        const auto add = [actions](const QString &name, const Availability &availability) {
            auto *item = new QTreeWidgetItem(actions, {name, availability.state, availability.reason});
            item->setToolTip(2, availability.reason.toHtmlEscaped());
        };
        const auto sending = sendAvailability(*channel);
        add(QStringLiteral("Send chat"), sending);
        add(QStringLiteral("Moderation role"), moderatorAvailability(*channel, sending));
        bool hasBrowserLink = !provider.isEmpty();
        if (const auto *youtube = dynamic_cast<const YouTubeChannel *>(channel.get()))
        {
            hasBrowserLink = youtube->browserUrl().isValid();
        }
        if (const auto *tiktok = dynamic_cast<const TikTokChannel *>(channel.get()))
        {
            hasBrowserLink = tiktok->browserUrl().isValid();
        }
        add(QStringLiteral("Open in browser"), !hasBrowserLink
                                                   ? Availability{QStringLiteral("Unavailable"), QStringLiteral("No browser URL is available for this destination.")}
                                                   : Availability{QStringLiteral("Available"), QStringLiteral("Open this destination from the split menu.")});
        add(QStringLiteral("Search loaded chat"), {QStringLiteral("Available"), QStringLiteral("Search messages currently loaded in this split.")});
        add(QStringLiteral("Label, save, or copy context"), {QStringLiteral("From a message"), QStringLiteral("Right-click a public chat message to find the actions available for that line.")});
    };
    QObject::connect(refresh, &QPushButton::clicked, dialog, update);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    update();
    showDialog(*dialog);
}

}  // namespace chatterino
