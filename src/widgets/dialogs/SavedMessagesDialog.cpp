// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/SavedMessagesDialog.hpp"

#include "Application.hpp"
#include "singletons/Paths.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/Theme.hpp"
#include "util/Clipboard.hpp"
#include "util/Twitch.hpp"
#include "widgets/dialogs/CrossChatTools.hpp"
#include "widgets/dialogs/LocalChatHistoryDialog.hpp"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace chatterino {
namespace {

QString sourceLabel(const SavedMessage &entry)
{
    return QStringLiteral("%1 · %2 · %3")
        .arg(entry.platform, entry.channel, entry.author);
}

}  // namespace

void SavedMessagesDialog::showFor(QWidget *parent)
{
    const auto &paths = getApp()->getPaths();
    auto *dialog = new SavedMessagesDialog(paths.miscDirectory,
                                           paths.messageLogDirectory, parent);
    dialog->show();
}

void SavedMessagesDialog::showForTwitchAuthor(QWidget *parent,
                                              const QString &author)
{
    const auto match = twitchUserNameRegexp().match(author);
    if (!match.hasMatch() || match.capturedLength() != author.size() ||
        !std::ranges::all_of(author, [](QChar ch) { return ch.unicode() < 128; }) ||
        getApp()->getStreamerMode()->isEnabled())
    {
        return;
    }

    const auto login = author.toLower();
    // Streamer mode hides scoped windows to preserve unsaved note text.
    // Reopening from the same profile restores that window.
    if (parent)
    {
        for (auto *child : parent->children())
        {
            auto *dialog = dynamic_cast<SavedMessagesDialog *>(child);
            if (dialog && dialog->twitchAuthor_ == login)
            {
                dialog->reload();
                dialog->show();
                dialog->raise();
                dialog->activateWindow();
                return;
            }
        }
    }

    const auto &paths = getApp()->getPaths();
    auto *dialog = new SavedMessagesDialog(paths.miscDirectory,
                                           paths.messageLogDirectory, parent,
                                           {}, login);
    dialog->show();
}

SavedMessagesDialog::SavedMessagesDialog(const QString &profileDirectory,
                                         const QString &logDirectory,
                                         QWidget *parent,
                                         const QString &selectedKey,
                                         const QString &twitchAuthor)
    : QDialog(parent)
    , profileDirectory_(profileDirectory)
    , logDirectory_(logDirectory)
    , twitchAuthor_(twitchAuthor)
{
    this->setAttribute(Qt::WA_DeleteOnClose);
    this->setWindowTitle(QStringLiteral("Saved Messages"));
    this->resize(780, 500);

    const auto *theme = getTheme();
    auto palette = theme->palette;
    palette.setColor(QPalette::Window, theme->window.background);
    palette.setColor(QPalette::WindowText, theme->window.text);
    palette.setColor(QPalette::Base, theme->messages.backgrounds.regular);
    palette.setColor(QPalette::Text, theme->messages.textColors.regular);
    this->setPalette(palette);

    auto *layout = new QVBoxLayout(this);
    if (!this->twitchAuthor_.isEmpty())
    {
        auto *scope = new QLabel(
            QStringLiteral("Twitch messages from %1").arg(this->twitchAuthor_),
            this);
        scope->setTextFormat(Qt::PlainText);
        scope->setWordWrap(true);
        layout->addWidget(scope);
        connect(getApp()->getStreamerMode(), &IStreamerMode::changed, this,
                [this](bool enabled) {
                    if (enabled)
                    {
                        this->hide();
                    }
                });
    }
    auto *toolbar = new QHBoxLayout;
    this->search_ = new QLineEdit(this);
    this->search_->setAccessibleName(QStringLiteral("Search saved messages"));
    this->search_->setPlaceholderText(
        QStringLiteral("Search messages, people, labels, channels, or notes"));
    this->search_->setClearButtonEnabled(true);
    toolbar->addWidget(this->search_, 1);
    auto *refresh = new QPushButton(QStringLiteral("Re&fresh"), this);
    toolbar->addWidget(refresh);
    auto *labels = new QPushButton(QStringLiteral("Labels…"), this);
    labels->setToolTip(QStringLiteral("Label accounts and search for them together across platforms."));
    toolbar->addWidget(labels);
    layout->addLayout(toolbar);

    auto *splitter = new QSplitter(this);
    splitter->setChildrenCollapsible(false);
    this->list_ = new QListWidget(splitter);
    this->list_->setAccessibleName(QStringLiteral("Saved messages"));
    this->list_->setUniformItemSizes(true);
    this->list_->setTextElideMode(Qt::ElideRight);
    auto *details = new QWidget(splitter);
    auto *detailLayout = new QVBoxLayout(details);
    detailLayout->setContentsMargins(6, 0, 0, 0);
    this->details_ = new QLabel(details);
    this->details_->setTextFormat(Qt::PlainText);
    this->details_->setWordWrap(true);
    detailLayout->addWidget(this->details_);
    this->message_ = new QPlainTextEdit(details);
    this->message_->setAccessibleName(QStringLiteral("Saved message text"));
    this->message_->setReadOnly(true);
    detailLayout->addWidget(this->message_, 2);
    auto *noteLabel = new QLabel(QStringLiteral("Private &note"), details);
    this->note_ = new QPlainTextEdit(details);
    this->note_->setPlaceholderText(QStringLiteral("Why did you save this?"));
    noteLabel->setBuddy(this->note_);
    detailLayout->addWidget(noteLabel);
    detailLayout->addWidget(this->note_, 1);
    splitter->addWidget(this->list_);
    splitter->addWidget(details);
    splitter->setSizes({300, 450});
    layout->addWidget(splitter, 1);

    this->status_ = new QLabel(this);
    this->status_->setTextFormat(Qt::PlainText);
    this->status_->setWordWrap(true);
    layout->addWidget(this->status_);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    this->copy_ = buttons->addButton(QStringLiteral("Copy message"),
                                     QDialogButtonBox::ActionRole);
    this->history_ = buttons->addButton(QStringLiteral("Open Twitch log day"),
                                        QDialogButtonBox::ActionRole);
    this->history_->setToolTip(QStringLiteral(
        "Opens that day in this profile’s chat logs, when available."));
    this->saveNote_ = buttons->addButton(QStringLiteral("Save note"),
                                         QDialogButtonBox::ActionRole);
    this->remove_ = buttons->addButton(QStringLiteral("Remove"),
                                       QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);

    connect(this->search_, &QLineEdit::textChanged, this, [this] {
        this->filterEntries();
    });
    connect(refresh, &QPushButton::clicked, this, [this] {
        this->reload();
    });
    connect(labels, &QPushButton::clicked, this, [this] {
        if (!this->twitchAuthor_.isEmpty())
        {
            showChatterLabels(this, this->profileDirectory_,
                              QStringLiteral("Twitch"), this->twitchAuthor_,
                              /*respectStreamerMode=*/true);
            return;
        }
        const auto *entry = this->selectedMessage();
        showChatterLabels(this, this->profileDirectory_,
                          entry ? entry->platform : QString{},
                          entry ? entry->author : QString{});
    });
    this->labelConnections_.managedConnect(chatterLabelsChanged(), [this](const QString &directory) {
        if (directory == this->profileDirectory_)
        {
            this->labels_ = loadChatterLabels(directory).value_or(ChatterLabels{});
            this->filterEntries();
        }
    });
    connect(this->list_, &QListWidget::currentItemChanged, this,
            &SavedMessagesDialog::showSelection);
    connect(this->note_, &QPlainTextEdit::textChanged, this,
            &SavedMessagesDialog::noteChanged);
    connect(this->saveNote_, &QPushButton::clicked, this,
            &SavedMessagesDialog::saveNote);
    connect(this->remove_, &QPushButton::clicked, this,
            &SavedMessagesDialog::removeSelected);
    connect(this->history_, &QPushButton::clicked, this,
            &SavedMessagesDialog::openLocalHistory);
    connect(this->copy_, &QPushButton::clicked, this, [this] {
        if (const auto *entry = this->selectedMessage())
        {
            crossPlatformCopy(entry->text);
            this->status_->setText(QStringLiteral("Message copied."));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, this,
            &SavedMessagesDialog::reject);

    this->reload(selectedKey);
    this->search_->setFocus();
}

const SavedMessage *SavedMessagesDialog::selectedMessage() const
{
    const auto *item = this->list_->currentItem();
    if (item == nullptr)
    {
        return nullptr;
    }

    const auto index = item->data(Qt::UserRole).toUInt();
    return index < this->entries_.size() ? &this->entries_[index] : nullptr;
}

void SavedMessagesDialog::reload(const QString &selectedKey)
{
    this->labels_ = loadChatterLabels(this->profileDirectory_).value_or(ChatterLabels{});
    const auto *previous = this->selectedMessage();
    const QString key = selectedKey.isEmpty() && previous != nullptr
                            ? previous->key
                            : selectedKey;
    auto entries = loadSavedMessages(this->profileDirectory_);
    if (!entries)
    {
        this->loaded_ = false;
        this->entries_.clear();
        this->filterEntries();
        this->status_->setText(entries.error());
        return;
    }

    this->loaded_ = true;
    this->entries_ = std::move(*entries);
    this->filterEntries(key);
}

void SavedMessagesDialog::filterEntries(const QString &selectedKey)
{
    const auto *previous = this->selectedMessage();
    const QString key = selectedKey.isEmpty() && previous != nullptr
                            ? previous->key
                            : selectedKey;
    const QSignalBlocker blocked(this->list_);
    this->list_->clear();
    const auto words = this->search_->text().split(u' ', Qt::SkipEmptyParts);
    size_t scopedCount = 0;
    for (size_t index = 0; index < this->entries_.size(); ++index)
    {
        const auto &entry = this->entries_[index];
        if (!this->twitchAuthor_.isEmpty() &&
            (entry.platform != QStringLiteral("Twitch") ||
             !std::ranges::all_of(entry.author, [](QChar ch) {
                 return ch.unicode() < 128;
             }) ||
             entry.author.compare(this->twitchAuthor_, Qt::CaseInsensitive) != 0))
        {
            continue;
        }
        ++scopedCount;
        auto label = sourceLabel(entry);
        const auto alias = chatterLabelFor(this->labels_, entry.platform, entry.author);
        if (!alias.isEmpty())
        {
            label += QStringLiteral(" · %1").arg(alias);
        }
        if (!std::ranges::all_of(words, [&](const auto &word) {
                return label.contains(word, Qt::CaseInsensitive) ||
                       entry.text.contains(word, Qt::CaseInsensitive) ||
                       entry.note.contains(word, Qt::CaseInsensitive);
            }))
        {
            continue;
        }

        auto *item = new QListWidgetItem(
            label + QStringLiteral(" — ") + entry.text.simplified().left(100),
            this->list_);
        item->setData(Qt::UserRole, static_cast<unsigned>(index));
        if (entry.key == key)
        {
            this->list_->setCurrentItem(item);
        }
    }

    if (this->list_->currentItem() == nullptr && this->list_->count() > 0)
    {
        this->list_->setCurrentRow(0);
    }
    this->showSelection();

    if (!this->loaded_)
    {
        return;
    }
    if (scopedCount == 0 && !this->twitchAuthor_.isEmpty())
    {
        this->status_->setText(QStringLiteral(
            "You have no saved Twitch messages from this account."));
    }
    else if (this->entries_.empty())
    {
        this->status_->setText(QStringLiteral(
            "Right-click a chat message and choose Save message for later."));
    }
    else if (this->list_->count() == 0)
    {
        this->status_->setText(QStringLiteral("No saved messages match."));
    }
    else
    {
        this->status_->setText(QStringLiteral("%1 of %2 saved")
                                   .arg(this->list_->count())
                                   .arg(scopedCount));
    }
}

void SavedMessagesDialog::showSelection()
{
    const auto *entry = this->selectedMessage();
    const QSignalBlocker blocked(this->note_);
    this->note_->setEnabled(entry != nullptr);
    this->copy_->setEnabled(entry != nullptr);
    this->remove_->setEnabled(entry != nullptr);
    this->saveNote_->setEnabled(entry != nullptr &&
                                this->drafts_.contains(entry->key));
    this->history_->setEnabled(entry != nullptr && entry->sentAt.isValid() &&
                               entry->platform == QStringLiteral("Twitch"));

    QString details;
    if (entry != nullptr)
    {
        details = sourceLabel(*entry);
        if (const auto alias = chatterLabelFor(this->labels_, entry->platform, entry->author);
            !alias.isEmpty())
        {
            details += QStringLiteral("\nPrivate label · %1").arg(alias);
        }
        if (entry->sentAt.isValid())
        {
            details += u'\n' + QLocale().toString(entry->sentAt.toLocalTime(),
                                                  QLocale::ShortFormat);
        }
    }
    this->details_->setText(details);
    this->message_->setPlainText(entry != nullptr ? entry->text : QString{});
    this->note_->setPlainText(entry != nullptr
                                  ? this->drafts_.value(entry->key, entry->note)
                                  : QString{});
}

void SavedMessagesDialog::noteChanged()
{
    if (const auto *entry = this->selectedMessage())
    {
        auto note = this->note_->toPlainText();
        if (note == entry->note)
        {
            this->drafts_.remove(entry->key);
        }
        else
        {
            this->drafts_.insert(entry->key, std::move(note));
        }
        this->saveNote_->setEnabled(this->drafts_.contains(entry->key));
    }
}

void SavedMessagesDialog::saveNote()
{
    if (const auto *entry = this->selectedMessage())
    {
        const auto key = entry->key;
        auto saved = setSavedMessageNote(this->profileDirectory_, key,
                                         this->note_->toPlainText());
        if (!saved)
        {
            this->status_->setText(saved.error());
            return;
        }
        this->drafts_.remove(key);
        this->reload(key);
        if (this->loaded_)
        {
            this->status_->setText(QStringLiteral("Note saved."));
        }
    }
}

void SavedMessagesDialog::removeSelected()
{
    const auto *entry = this->selectedMessage();
    if (entry == nullptr)
    {
        return;
    }
    const auto key = entry->key;
    if (QMessageBox::question(
            this, QStringLiteral("Remove saved message"),
            QStringLiteral("Remove this saved message and its private note?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) != QMessageBox::Yes)
    {
        return;
    }

    auto removed = removeSavedMessage(this->profileDirectory_, key);
    if (!removed)
    {
        this->status_->setText(removed.error());
        return;
    }
    this->drafts_.remove(key);
    this->reload();
}

void SavedMessagesDialog::openLocalHistory()
{
    auto *streamerMode = getApp()->getStreamerMode();
    if (!this->twitchAuthor_.isEmpty() && streamerMode->isEnabled())
    {
        return;
    }
    if (const auto *entry = this->selectedMessage();
        entry != nullptr && entry->sentAt.isValid() &&
        entry->platform == QStringLiteral("Twitch"))
    {
        auto *dialog = new LocalChatHistoryDialog(
            entry->channel, this->logDirectory_, this,
            entry->sentAt.toLocalTime().date());
        dialog->setPalette(this->palette());
        if (!this->twitchAuthor_.isEmpty())
        {
            connect(streamerMode, &IStreamerMode::changed, dialog,
                    [dialog](bool enabled) {
                        if (enabled)
                        {
                            dialog->close();
                        }
                    });
        }
        dialog->show();
    }
}

void SavedMessagesDialog::reject()
{
    if (!this->drafts_.isEmpty() &&
        QMessageBox::question(
            this, QStringLiteral("Discard unsaved notes"),
            QStringLiteral("Close Saved Messages and discard unsaved notes?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) != QMessageBox::Yes)
    {
        return;
    }
    QDialog::reject();
}

}  // namespace chatterino
