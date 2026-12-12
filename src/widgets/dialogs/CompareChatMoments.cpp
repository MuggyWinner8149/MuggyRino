// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "Application.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/LocalHistorySearch.hpp"
#include "widgets/dialogs/HistoryPowerTools.hpp"
#include "widgets/dialogs/MoltorinoDialogTheme.hpp"

#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QtConcurrentRun>
#include <QTimeEdit>
#include <QTimeZone>
#include <QVBoxLayout>

#include <array>
#include <memory>
#include <utility>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;
using namespace localhistory;

constexpr auto CHANNEL_COUNT = 2;

QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString describeWindow(const LogTimeWindow &window)
{
    const auto full = u"yyyy-MM-dd HH:mm:ss"_s;
    const auto endFormat =
        window.first.date() == window.last.date() ? u"HH:mm:ss"_s : full;
    return u"%1 to %2"_s.arg(window.first.toString(full),
                             window.last.toString(endFormat));
}

struct Scan {
    QString source;
    LogTimeWindow window;
    Result result;
};

QString describeCoverage(const Scan &scan)
{
    const auto &result = scan.result;
    QStringList lines{scan.source, describeWindow(scan.window)};
    if (result.directoryUnavailable)
    {
        lines.append(u"The configured log folder is unavailable."_s);
    }
    else if (result.filesRead == 0 && result.unreadableFiles == 0 &&
             !result.limited && !result.canceled)
    {
        lines.append(u"No daily logs found for this channel and date."_s);
    }
    else
    {
        const auto matches = result.hits.size() == 1
                                 ? u"1 match"_s
                                 : u"%1 matches"_s.arg(result.hits.size());
        const auto files = result.filesRead == 1
                               ? u"1 daily file read"_s
                               : u"%1 daily files read"_s.arg(result.filesRead);
        lines.append(u"%1 · %2"_s.arg(matches, files));
    }
    if (result.unparsedTimestamps > 0)
    {
        lines.append(u"Skipped %1 lines without a readable time."_s.arg(
            result.unparsedTimestamps));
    }
    if (result.unreadableFiles > 0 || result.longLinesSkipped > 0)
    {
        lines.append(u"Skipped %1 unreadable files and %2 oversized lines."_s
                         .arg(result.unreadableFiles)
                         .arg(result.longLinesSkipped));
    }
    if (result.canceled)
    {
        lines.append(u"Stopped. Results may be incomplete."_s);
    }
    else if (result.limited || result.sampledFileTails)
    {
        lines.append(
            u"Partial coverage due to scan limits or large log files."_s);
    }
    return lines.join(u'\n');
}

class CompareMomentsDialog final : public QDialog
{
public:
    explicit CompareMomentsDialog(QWidget *parent,
                                  const Line *initial = nullptr)
        : QDialog(parent)
        , form_(new QWidget(this))
        , date_(new QDateEdit(initial ? initial->date : QDate::currentDate(),
                              this->form_))
        , clock_(new QTimeEdit(initial ? initial->time : QTime::currentTime(),
                               this->form_))
        , radius_(new QSpinBox(this->form_))
        , run_(new QPushButton(u"Compare chats"_s, this))
        , cancel_(new QPushButton(u"Stop scan"_s, this))
        , status_(plainLabel({}, this))
        , watcher_(new QFutureWatcher<Response>(this))
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Same-moment chat search"_s);
        this->resize(900, 575);
        auto *root = new QVBoxLayout(this);
        root->addWidget(plainLabel(
            u"Compare two channels at the same moment using their recorded chat logs."_s,
            this));

        auto *inputs = new QVBoxLayout(this->form_);
        inputs->setContentsMargins(0, 0, 0, 0);
        auto *timeRow = new QHBoxLayout;
        this->date_->setCalendarPopup(true);
        this->date_->setDisplayFormat(u"yyyy-MM-dd"_s);
        this->clock_->setDisplayFormat(u"HH:mm:ss"_s);
        this->radius_->setRange(5, 300);
        this->radius_->setValue(30);
        for (const auto &[text, field] :
             std::array<std::pair<QString, QWidget *>, 3>{
                 {{u"&Date"_s, this->date_},
                  {u"&Log time"_s, this->clock_},
                  {u"Seconds either side"_s, this->radius_}}})
        {
            auto *label = new QLabel(text, this->form_);
            label->setBuddy(field);
            field->setAccessibleName(label->text().remove(u'&'));
            timeRow->addWidget(label);
            timeRow->addWidget(field);
        }
        timeRow->addStretch(1);
        inputs->addLayout(timeRow);

        auto *sources = new QGridLayout;
        sources->setColumnStretch(2, 1);
        sources->addWidget(new QLabel(u"Platform"_s, this->form_), 0, 1);
        sources->addWidget(
            new QLabel(u"Channel as named in chat history"_s, this->form_), 0,
            2);
        sources->addWidget(new QLabel(u"Time offset"_s, this->form_), 0, 3);
        auto *splitter = new QSplitter(Qt::Horizontal, this);
        for (size_t i = 0; i < this->panes_.size(); ++i)
        {
            auto &pane = this->panes_[i];
            const auto row = static_cast<int>(i) + 1;
            pane.platform = new QComboBox(this->form_);
            pane.platform->addItems(
                {u"Twitch"_s, u"Kick"_s, u"YouTube"_s, u"TikTok"_s});
            pane.platform->setCurrentIndex(static_cast<int>(i));
            pane.platform->setAccessibleName(u"Channel %1 platform"_s.arg(row));
            pane.channel = new QLineEdit(this->form_);
            pane.channel->setMaxLength(256);
            pane.channel->setPlaceholderText(u"Exact channel name"_s);
            pane.channel->setAccessibleName(u"Channel %1 name"_s.arg(row));
            pane.offset = new QSpinBox(this->form_);
            pane.offset->setRange(-3600, 3600);
            pane.offset->setSuffix(u" s"_s);
            pane.offset->setAccessibleName(
                u"Channel %1 offset in seconds"_s.arg(row));
            sources->addWidget(
                new QLabel(u"Channel %1"_s.arg(row), this->form_), row, 0);
            sources->addWidget(pane.platform, row, 1);
            sources->addWidget(pane.channel, row, 2);
            sources->addWidget(pane.offset, row, 3);

            auto *results = new QWidget(splitter);
            auto *column = new QVBoxLayout(results);
            column->setContentsMargins(0, 0, 0, 0);
            pane.coverage = plainLabel(u"Channel %1"_s.arg(row), results);
            pane.messages = new QPlainTextEdit(results);
            pane.messages->setAccessibleName(u"Channel %1 messages"_s.arg(row));
            pane.messages->setPlaceholderText(
                u"Matching log lines will appear here."_s);
            pane.messages->setReadOnly(true);
            pane.messages->setUndoRedoEnabled(false);
            column->addWidget(pane.coverage);
            column->addWidget(pane.messages, 1);
            splitter->addWidget(results);
            splitter->setStretchFactor(static_cast<int>(i), 1);
        }
        if (initial)
        {
            this->panes_[0].platform->setCurrentText(initial->platform);
            this->panes_[0].channel->setText(initial->channel);
        }
        inputs->addLayout(sources);
        inputs->addWidget(plainLabel(
            u"Use the clock printed in the logs. For a feed delayed by 20 seconds, enter +20 to read 20 seconds later for that channel."_s,
            this->form_));
        root->addWidget(this->form_);
        root->addWidget(splitter, 1);
        root->addWidget(this->status_);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        buttons->addButton(this->run_, QDialogButtonBox::ActionRole);
        buttons->addButton(this->cancel_, QDialogButtonBox::ActionRole);
        root->addWidget(buttons);
        this->run_->setDefault(true);
        this->cancel_->setAutoDefault(false);
        this->cancel_->setEnabled(false);
        QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                         &QDialog::close);
        QObject::connect(this->run_, &QPushButton::clicked, this, [this] {
            this->scan();
        });
        QObject::connect(this->cancel_, &QPushButton::clicked, this, [this] {
            if (this->stop_)
            {
                this->stop_->store(true, std::memory_order_relaxed);
                this->cancel_->setEnabled(false);
                this->status_->setText(u"Stopping scan…"_s);
            }
        });
        QObject::connect(this->watcher_, &QFutureWatcher<Response>::finished,
                         this, [this] {
                             this->finish();
                         });
        installMoltorinoDialogTheme(this);
        this->panes_[initial ? 1 : 0].channel->setFocus();
    }

    ~CompareMomentsDialog() override
    {
        if (this->stop_)
        {
            this->stop_->store(true, std::memory_order_relaxed);
        }
    }

private:
    struct Pane {
        QComboBox *platform = nullptr;
        QLineEdit *channel = nullptr;
        QSpinBox *offset = nullptr;
        QLabel *coverage = nullptr;
        QPlainTextEdit *messages = nullptr;
    };
    using Response = std::array<Scan, CHANNEL_COUNT>;

    void scan()
    {
        if (this->stop_)
        {
            return;
        }
        const auto configured = getSettings()->logPath.getValue();
        const auto directory = configured.isEmpty()
                                   ? getApp()->getPaths().messageLogDirectory
                                   : configured;
        const auto timestampFormat =
            getSettings()->logTimestampFormat.getValue();
        const QDateTime moment(this->date_->date(), this->clock_->time(),
                               QTimeZone::UTC);
        std::array<Query, CHANNEL_COUNT> queries;
        for (size_t i = 0; i < this->panes_.size(); ++i)
        {
            auto &pane = this->panes_[i];
            const auto channel = pane.channel->text().trimmed();
            if (channel.isEmpty() || channel == u"#" || channel == u"@")
            {
                this->status_->setText(
                    u"Enter the exact names of both channels."_s);
                pane.channel->setFocus();
                return;
            }
            const auto target = moment.addSecs(pane.offset->value());
            const auto radius = this->radius_->value();
            const LogTimeWindow window{target.addSecs(-radius),
                                       target.addSecs(radius)};
            queries[i] = {
                .directory = directory,
                .from = window.first.date(),
                .through = window.last.date(),
                .channel = channel,
                .chatOnly = true,
                .sampleLimit = 120,
                .platform = pane.platform->currentText(),
                .exactChannel = true,
                .timestampFormat = timestampFormat,
                .printedTime = window,
                .contextRows = 0,
            };
        }
        for (auto &pane : this->panes_)
        {
            pane.messages->clear();
            pane.coverage->setText(u"Reading recorded chat…"_s);
        }
        this->form_->setEnabled(false);
        this->run_->setEnabled(false);
        this->cancel_->setEnabled(true);
        this->status_->setText(u"Reading local logs…"_s);
        this->stop_ = std::make_shared<std::atomic_bool>(false);
        this->watcher_->setFuture(QtConcurrent::run(
            [queries = std::move(queries), stop = this->stop_] {
                Response response;
                for (size_t i = 0; i < queries.size(); ++i)
                {
                    const auto &query = queries[i];
                    response[i] = {
                        u"%1 · %2"_s.arg(query.platform, query.channel),
                        *query.printedTime, search(query, *stop)};
                }
                return response;
            }));
    }

    void finish()
    {
        const auto response = this->watcher_->result();
        this->stop_.reset();
        this->form_->setEnabled(true);
        this->run_->setEnabled(true);
        this->cancel_->setEnabled(false);
        this->status_->setText(
            u"Comparison covers only recorded daily chat logs."_s);
        for (size_t i = 0; i < this->panes_.size(); ++i)
        {
            auto &pane = this->panes_[i];
            const auto &scan = response[i];
            pane.coverage->setText(describeCoverage(scan));
            QStringList lines;
            for (auto hit = scan.result.hits.rbegin();
                 hit != scan.result.hits.rend(); ++hit)
            {
                auto line = hit->line.raw.left(2048);
                if (hit->line.raw.size() > line.size())
                {
                    line += u'…';
                }
                lines.append(u"%1  %2"_s.arg(
                    hit->line.date.toString(Qt::ISODate), line));
            }
            pane.messages->setPlaceholderText(u"No messages to display."_s);
            pane.messages->setPlainText(lines.join(u'\n'));
        }
    }

    QWidget *form_;
    QDateEdit *date_;
    QTimeEdit *clock_;
    QSpinBox *radius_;
    QPushButton *run_;
    QPushButton *cancel_;
    QLabel *status_;
    QFutureWatcher<Response> *watcher_;
    std::array<Pane, CHANNEL_COUNT> panes_;
    std::shared_ptr<std::atomic_bool> stop_;
};

}  // namespace

void showCompareChatMoments(QWidget *parent)
{
    (new CompareMomentsDialog(parent))->show();
}

void showCompareChatMoments(QWidget *parent, const localhistory::Line &initial)
{
    (new CompareMomentsDialog(parent, &initial))->show();
}

}  // namespace chatterino
