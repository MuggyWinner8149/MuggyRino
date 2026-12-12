// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/LocalChatHistoryDialog.hpp"

#include <QComboBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTextCursor>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace chatterino {
namespace {

constexpr qint64 MAX_PAGE_BYTES = 64 * 1024;
constexpr int MAX_PAGE_LINES = 200;

QString twitchLogStem(const QString &channel)
{
    static const QRegularExpression login(
        QStringLiteral("\\A[A-Za-z0-9_]{1,25}\\z"));
    if (!login.match(channel).hasMatch())
    {
        return {};
    }

    // LoggingChannel prefixes Windows device names on every platform.
    static const QRegularExpression device(
        QStringLiteral("\\A(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])\\z"));
    return device.match(channel.toUpper()).hasMatch() ? u'_' + channel
                                                      : channel;
}

}  // namespace

LocalChatHistoryDialog::LocalChatHistoryDialog(QString channel,
                                               QString profileLogDirectory,
                                               QWidget *parent,
                                               const QDate &requestedDate)
    : QDialog(parent)
    , fileStem_(twitchLogStem(channel))
    , profileLogDirectory_(std::move(profileLogDirectory))
    , dates_(new QComboBox(this))
    , messages_(new QPlainTextEdit(this))
    , status_(new QLabel(this))
    , earlier_(new QPushButton(QStringLiteral("Earlier page"), this))
    , newer_(new QPushButton(QStringLiteral("Newer page"), this))
{
    this->setAttribute(Qt::WA_DeleteOnClose);
    this->setWindowTitle(
        QStringLiteral("Local chat history · #%1").arg(channel));
    this->resize(690, 490);

    auto *layout = new QVBoxLayout(this);
    auto *description = new QLabel(
        QStringLiteral("Saved messages in this profile’s default log folder. "
                       "Gaps are possible, even on a listed date."),
        this);
    description->setWordWrap(true);
    layout->addWidget(description);

    auto *toolbar = new QHBoxLayout;
    auto *dateLabel = new QLabel(QStringLiteral("History &date"), this);
    dateLabel->setBuddy(this->dates_);
    toolbar->addWidget(dateLabel);
    toolbar->addWidget(this->dates_, 1);
    auto *refresh = new QPushButton(QStringLiteral("&Refresh"), this);
    refresh->setToolTip(QStringLiteral("Find recorded dates and reload the "
                                       "latest page for the selected date."));
    toolbar->addWidget(refresh);
    layout->addLayout(toolbar);

    this->messages_->setAccessibleName(QStringLiteral("Locally saved messages"));
    this->messages_->setReadOnly(true);
    this->messages_->setUndoRedoEnabled(false);
    layout->addWidget(this->messages_, 1);

    this->status_->setTextFormat(Qt::PlainText);
    this->status_->setWordWrap(true);
    layout->addWidget(this->status_);

    auto *pagination = new QHBoxLayout;
    pagination->addWidget(this->earlier_);
    pagination->addWidget(this->newer_);
    pagination->addStretch(1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    pagination->addWidget(buttons);
    layout->addLayout(pagination);

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(refresh, &QPushButton::clicked, this,
            [this] { this->refreshDates(); });
    connect(this->dates_, &QComboBox::currentIndexChanged, this,
            &LocalChatHistoryDialog::resetPage);
    connect(this->earlier_, &QPushButton::clicked, this, [this] {
        if (this->pageStart_ > 0)
        {
            this->forward_.push_back(this->pageEnd_);
            this->loadPage(this->pageStart_);
        }
    });
    connect(this->newer_, &QPushButton::clicked, this, [this] {
        if (!this->forward_.empty())
        {
            const auto end = this->forward_.back();
            this->forward_.pop_back();
            this->loadPage(end);
        }
    });

    this->refreshDates(requestedDate);
}

QString LocalChatHistoryDialog::channelDirectory() const
{
    if (this->fileStem_.isEmpty() || this->profileLogDirectory_.isEmpty())
    {
        return {};
    }

    QString path = this->profileLogDirectory_;
    for (const auto &component :
         {QStringLiteral("Twitch"), QStringLiteral("Channels"), this->fileStem_})
    {
        const QFileInfo folder(path);
        if (folder.isSymLink() || !folder.isDir())
        {
            return {};
        }
        path = QDir(path).filePath(component);
    }
    const QFileInfo channelFolder(path);
    if (channelFolder.isSymLink() || !channelFolder.isDir())
    {
        return {};
    }
    return path;
}

void LocalChatHistoryDialog::refreshDates(const QDate &requestedDate)
{
    const QString current = requestedDate.isValid()
                                ? requestedDate.toString(Qt::ISODate)
                                : this->dates_->currentText();
    const QString path = this->channelDirectory();
    {
        const QSignalBlocker blocked(this->dates_);
        this->dates_->clear();
        if (!path.isEmpty())
        {
            const QString prefix = this->fileStem_ + u'-';
            const auto files = QDir(path).entryList(
                {prefix + QStringLiteral("*.log")},
                QDir::Files | QDir::NoSymLinks, QDir::Name | QDir::Reversed);
            for (const auto &file : files)
            {
                if (file.size() == prefix.size() + 14)
                {
                    const QString date = file.mid(prefix.size(), 10);
                    if (QDate::fromString(date, Qt::ISODate).isValid())
                    {
                        this->dates_->addItem(date, file);
                    }
                }
            }
        }
        if (!current.isEmpty())
        {
            int selected = this->dates_->findText(current);
            if (selected < 0)
            {
                // Keep an unrecorded requested day visible without loading
                // an unrelated day or creating a log.
                selected = this->dates_->count();
                this->dates_->addItem(current);
            }
            this->dates_->setCurrentIndex(selected);
        }
        this->dates_->setEnabled(this->dates_->count() > 0);
    }
    this->resetPage();
}

void LocalChatHistoryDialog::resetPage()
{
    this->forward_.clear();
    this->loadPage(-1);
}

void LocalChatHistoryDialog::clearPage(const QString &status)
{
    this->pageStart_ = 0;
    this->pageEnd_ = 0;
    this->forward_.clear();
    this->messages_->clear();
    this->status_->setText(status);
    this->earlier_->setEnabled(false);
    this->newer_->setEnabled(false);
}

void LocalChatHistoryDialog::loadPage(qint64 end)
{
    const QString directory = this->channelDirectory();
    const QString fileName = this->dates_->currentData().toString();
    if (fileName.isEmpty() || directory.isEmpty())
    {
        const auto date = this->dates_->currentText();
        if (!date.isEmpty())
        {
            this->clearPage(QStringLiteral(
                                "%1 is not recorded in this profile’s local "
                                "chat history.")
                                .arg(date));
            return;
        }
        this->clearPage(QStringLiteral(
            "No local daily logs for this channel. To save future messages, "
            "see Settings → Moderation → Logs."));
        return;
    }

    const QFileInfo log(QDir(directory).filePath(fileName));
    QFile file(log.filePath());
    if (log.isSymLink() || !log.isFile() || !file.open(QIODevice::ReadOnly))
    {
        this->clearPage(QStringLiteral(
            "This daily log is no longer available. Refresh the dates."));
        return;
    }

    const auto size = file.size();
    if (end > size)
    {
        this->clearPage(QStringLiteral(
            "The log changed. Refresh to reload the latest page."));
        return;
    }
    end = end < 0 ? size : end;
    const auto start = std::max<qint64>(0, end - MAX_PAGE_BYTES);

    // Inspect the preceding byte before discarding a partial first line.
    bool startsOnNewLine = start == 0;
    if (start > 0 && file.seek(start - 1))
    {
        startsOnNewLine = file.read(1) == "\n";
    }
    if (!file.seek(start))
    {
        this->clearPage(QStringLiteral("Could not open this part of the log."));
        return;
    }
    const QByteArray bytes = file.read(end - start);
    if (bytes.size() != end - start)
    {
        this->clearPage(QStringLiteral(
            "The log changed or could not be read. Refresh to retry."));
        return;
    }

    qsizetype cursor = bytes.size() - (bytes.endsWith('\n') ? 1 : 0);
    int lines = 0;
    while (lines < MAX_PAGE_LINES && cursor > 0)
    {
        cursor = bytes.lastIndexOf('\n', cursor - 1);
        if (cursor >= 0)
        {
            ++lines;
        }
    }
    qsizetype first = lines == MAX_PAGE_LINES ? cursor + 1 : 0;
    // A single line exceeding the byte budget cannot be rendered in full.
    // Keep the earlier cursor advancing across it and mark the omitted text.
    bool skippedLongLine = false;
    if (first == 0 && !startsOnNewLine)
    {
        const auto delimiter = bytes.indexOf('\n');
        if (delimiter < 0 || delimiter == bytes.size() - 1)
        {
            first = bytes.size();
            skippedLongLine = true;
        }
        else
        {
            first = delimiter + 1;
        }
    }

    this->pageStart_ = skippedLongLine ? start : start + first;
    this->pageEnd_ = end;
    this->messages_->setPlainText(QString::fromUtf8(bytes.mid(first)));
    this->messages_->moveCursor(QTextCursor::End);
    if (skippedLongLine)
    {
        this->status_->setText(
            QStringLiteral("A line exceeds the page limit and was omitted."));
    }
    else if (bytes.isEmpty())
    {
        this->status_->setText(QStringLiteral("This daily log is empty."));
    }
    else if (this->pageStart_ == 0)
    {
        this->status_->setText(
            QStringLiteral("Start of the saved log for this date."));
    }
    else
    {
        this->status_->setText(QStringLiteral(
            "Showing one page of this date. Scroll or use Earlier page."));
    }
    this->earlier_->setEnabled(this->pageStart_ > 0);
    this->newer_->setEnabled(!this->forward_.empty());
}

}  // namespace chatterino
