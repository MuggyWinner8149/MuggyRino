// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/HistoryPowerTools.hpp"

#include "Application.hpp"
#include "controllers/filters/FilterRecord.hpp"
#include "controllers/filters/lang/Filter.hpp"
#include "controllers/highlights/HighlightBlacklistUser.hpp"
#include "controllers/highlights/HighlightPhrase.hpp"
#include "controllers/highlights/HighlightWordList.hpp"
#include "messages/Message.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/Clipboard.hpp"
#include "util/LocalHistorySearch.hpp"
#include "widgets/dialogs/MoltorinoDialogTheme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QtConcurrentRun>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>

namespace chatterino {
namespace {

using namespace localhistory;
using namespace Qt::StringLiterals;

enum class PreviewRule { Phrase, RegularExpression, SplitFilter };
constexpr int RULE_SAMPLE_LIMIT = 1000;
constexpr size_t RULE_OVERLAP_LIMIT = 64;

QString logDirectory()
{
    const auto configured = getSettings()->logPath.getValue();
    return configured.isEmpty() ? getApp()->getPaths().messageLogDirectory
                                : configured;
}

struct MomentRows {
    QStringList before;
    QStringList after;
};

MomentRows nearbyRows(const Hit &hit)
{
    MomentRows rows;
    bool passed = false;
    for (const auto &line : hit.context)
    {
        if (line.startsWith(u"→ "))
        {
            passed = true;
        }
        else
        {
            (passed ? rows.after : rows.before).append(line.mid(2));
        }
    }
    return passed ? rows : MomentRows{};
}

std::optional<QString> unsupportedFilterField(const QString &expression)
{
    filters::Tokenizer tokens(expression);
    while (tokens.hasNext())
    {
        const auto token = tokens.next();
        if (tokens.tokenType() == filters::IDENTIFIER &&
            token != u"message.content" && token != u"message.length" &&
            token != u"author.name" && token != u"channel.name")
        {
            return token;
        }
    }
    return std::nullopt;
}

MessagePlatform platformOf(const QString &platform)
{
    if (platform == u"Kick")
    {
        return MessagePlatform::Kick;
    }
    if (platform == u"YouTube")
    {
        return MessagePlatform::YouTube;
    }
    if (platform == u"TikTok")
    {
        return MessagePlatform::TikTok;
    }
    return MessagePlatform::AnyOrTwitch;
}

filters::ContextMap loggedFields(const Line &line)
{
    return {{u"message.content"_s, line.text},
            {u"message.length"_s, static_cast<int>(line.text.size())},
            {u"author.name"_s, line.author},
            {u"channel.name"_s, line.channel}};
}

struct DraftRule {
    std::optional<HighlightPhrase> highlight;
    std::shared_ptr<filters::Filter> filter;
    bool previewAlert = false;

    std::shared_ptr<const std::vector<HighlightPhrase>> messageRules;
    std::shared_ptr<const std::vector<HighlightPhrase>> userRules;
    std::shared_ptr<const std::vector<HighlightWordList>> wordLists;
    std::shared_ptr<const std::vector<HighlightBlacklistUser>> blacklist;
    std::vector<FilterRecordPtr> contentFilters;

    Evaluation evaluate(const Line &line) const
    {
        const auto platform = platformOf(line.platform);
        const bool blocked =
            std::ranges::any_of(*blacklist, [&](const auto &rule) {
                return rule.isMatch(line.author);
            });
        const auto fields = loggedFields(line);
        const bool affected =
            this->filter ? !this->filter->execute(fields).toBool()
                         : !blocked && this->highlight->isMatch(line.text);
        if (!affected)
        {
            return {};
        }

        QStringList overlaps;
        const auto collect = [&](const auto &rules, const QString &subject,
                                 const QString &kind) {
            for (const auto &rule :
                 *rules | std::views::take(RULE_OVERLAP_LIMIT))
            {
                if (overlaps.size() >= 6)
                {
                    break;
                }
                if (rule.getChannelScope().appliesTo(platform, line.channel) &&
                    rule.isMatch(subject))
                {
                    overlaps.append(kind.arg(rule.getPattern().left(120)));
                }
            }
        };
        if (!blocked)
        {
            collect(this->messageRules, line.text, u"Message highlight: %1"_s);
            collect(this->userRules, line.author, u"User highlight: %1"_s);
            for (const auto &list :
                 *this->wordLists | std::views::take(RULE_OVERLAP_LIMIT))
            {
                if (overlaps.size() >= 6)
                {
                    break;
                }
                if (list.enabled() &&
                    list.match(line.text, line.channel, platform,
                               HighlightWordListMatchMode::MatchOnly)
                        .matched)
                {
                    overlaps.append(
                        u"Word list: %1"_s.arg(list.name().left(120)));
                }
            }
        }
        for (const auto &record : this->contentFilters)
        {
            if (overlaps.size() >= 6)
            {
                break;
            }
            if (!record->filter(fields))
            {
                overlaps.append(u"Saved filter would hide: %1"_s.arg(
                    record->getName().left(120)));
            }
        }

        return {this->filter         ? u"Would hide"_s
                : this->previewAlert ? u"Would highlight and alert"_s
                                     : u"Would highlight"_s,
                overlaps.join(u'\n'), true};
    }
};

Evaluator buildEvaluator(PreviewRule type, const QString &pattern,
                         bool sensitive, bool alert, QString &error)
{
    auto draft = std::make_shared<DraftRule>();
    if (pattern.trimmed().isEmpty())
    {
        error = u"Enter a draft rule first."_s;
        return {};
    }
    if (type == PreviewRule::SplitFilter)
    {
        if (const auto missing = unsupportedFilterField(pattern))
        {
            error =
                u"Local logs don’t contain the field %1. Use message.content, message.length, author.name, or channel.name."_s
                    .arg(*missing);
            return {};
        }
        auto parsed = filters::Filter::fromString(pattern);
        if (const auto *invalid = std::get_if<filters::FilterError>(&parsed))
        {
            error = invalid->message;
            return {};
        }
        auto &filter = std::get<filters::Filter>(parsed);
        if (filter.returnType() != filters::Type::Bool)
        {
            error = u"A split filter must return true or false."_s;
            return {};
        }
        draft->filter = std::make_shared<filters::Filter>(std::move(filter));
    }
    else
    {
        draft->highlight.emplace(pattern, false, false, false,
                                 type == PreviewRule::RegularExpression,
                                 sensitive, QString{}, QColor(Qt::yellow),
                                 QColor(Qt::yellow));
        if (!draft->highlight->isValid())
        {
            error =
                u"The regular expression is invalid. Check the pattern and try again."_s;
            return {};
        }
        draft->previewAlert = alert;
    }

    auto *settings = getSettings();
    draft->messageRules = settings->highlightedMessages.readOnly();
    draft->userRules = settings->highlightedUsers.readOnly();
    draft->wordLists = settings->highlightWordLists.readOnly();
    draft->blacklist = settings->blacklistedUsers.readOnly();
    for (const auto &record : *settings->filterRecords.readOnly())
    {
        if (draft->contentFilters.size() >= RULE_OVERLAP_LIMIT)
        {
            break;
        }
        if (record && record->valid() &&
            !unsupportedFilterField(record->getFilter()))
        {
            draft->contentFilters.push_back(record);
        }
    }
    return [draft](const Line &line) {
        return draft->evaluate(line);
    };
}

class HistoryPowerDialog final : public QDialog
{
public:
    HistoryPowerDialog(QWidget *parent, bool ruleMode)
        : QDialog(parent)
        , ruleMode_(ruleMode)
        , form_(new QWidget(this))
        , pattern_(new QLineEdit(form_))
        , kind_(new QComboBox(form_))
        , channel_(new QLineEdit(form_))
        , author_(new QLineEdit(form_))
        , first_(new QDateEdit(QDate::currentDate().addDays(-27), form_))
        , last_(new QDateEdit(QDate::currentDate(), form_))
        , run_(new QPushButton(ruleMode ? u"Run preview"_s : u"Search logs"_s,
                               this))
        , cancel_(new QPushButton(u"Stop scan"_s, this))
        , results_(new QTreeWidget(this))
        , context_(new QPlainTextEdit(this))
        , status_(new QLabel(this))
        , watcher_(new QFutureWatcher<Result>(this))
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(ruleMode ? u"Preview a rule against chat history"_s
                                      : u"Search local chat history"_s);
        this->resize(820, 625);
        auto *layout = new QVBoxLayout(this);
        auto *intro = new QLabel(
            ruleMode
                ? u"A quiet test against recorded chat. Highlights respect the logged sender blacklist. Filter true keeps a line, false hides it."_s
                : u"Search daily chat logs in this MuggyRino profile. Select a match to read the lines around it."_s,
            this);
        intro->setWordWrap(true);
        layout->addWidget(intro);

        auto *fields = new QFormLayout(this->form_);
        fields->setContentsMargins(0, 0, 0, 0);
        this->kind_->setAccessibleName(ruleMode ? u"Rule type"_s
                                                : u"Search type"_s);
        this->pattern_->setAccessibleName(ruleMode ? u"Draft rule"_s
                                                   : u"Search text"_s);
        this->pattern_->setMaxLength(512);
        this->pattern_->setClearButtonEnabled(true);
        if (ruleMode)
        {
            this->kind_->addItems({u"Highlight phrase"_s,
                                   u"Highlight regular expression"_s,
                                   u"Split filter expression"_s});
            this->sensitive_ = new QCheckBox(u"Match case"_s, this->form_);
            this->alert_ =
                new QCheckBox(u"Show a would-alert label"_s, this->form_);
            auto *options = new QWidget(this->form_);
            auto *optionRow = new QHBoxLayout(options);
            optionRow->setContentsMargins(0, 0, 0, 0);
            optionRow->addWidget(this->sensitive_);
            optionRow->addWidget(this->alert_);
            optionRow->addStretch(1);
            fields->addRow(u"Rule type"_s, this->kind_);
            fields->addRow(u"Draft rule"_s, this->pattern_);
            fields->addRow(options);
            QObject::connect(this->kind_, &QComboBox::currentIndexChanged, this,
                             [this] {
                                 this->updateInputHint();
                             });
        }
        else
        {
            this->kind_->addItems({u"Text contains"_s, u"Link contains"_s,
                                   u"Exact emote token"_s});
            fields->addRow(u"Search type"_s, this->kind_);
            fields->addRow(u"Search for"_s, this->pattern_);
            QObject::connect(this->kind_, &QComboBox::currentIndexChanged, this,
                             [this] {
                                 this->updateInputHint();
                             });
        }
        this->updateInputHint();
        this->channel_->setAccessibleName(u"Channel name contains"_s);
        this->channel_->setPlaceholderText(u"Any channel"_s);
        this->channel_->setMaxLength(128);
        fields->addRow(u"Channel"_s, this->channel_);
        this->author_->setAccessibleName(u"Author username"_s);
        this->author_->setPlaceholderText(
            u"Any author, or enter an exact username"_s);
        this->author_->setMaxLength(128);
        fields->addRow(u"Author"_s, this->author_);
        auto *dateRow = new QWidget(this->form_);
        auto *dates = new QHBoxLayout(dateRow);
        dates->setContentsMargins(0, 0, 0, 0);
        this->first_->setAccessibleName(u"First log date"_s);
        this->last_->setAccessibleName(u"Last log date"_s);
        for (auto *date : {this->first_, this->last_})
        {
            date->setCalendarPopup(true);
            date->setDisplayFormat(u"yyyy-MM-dd"_s);
        }
        dates->addWidget(this->first_);
        dates->addWidget(new QLabel(u"through"_s, dateRow));
        dates->addWidget(this->last_);
        dates->addStretch(1);
        fields->addRow(u"Log dates"_s, dateRow);
        layout->addWidget(this->form_);

        auto *splitter = new QSplitter(Qt::Vertical, this);
        this->results_->setAccessibleName(ruleMode ? u"Rule preview matches"_s
                                                   : u"Chat history matches"_s);
        this->results_->setRootIsDecorated(false);
        this->results_->setUniformRowHeights(true);
        this->results_->setAlternatingRowColors(true);
        this->results_->setTextElideMode(Qt::ElideRight);
        this->results_->setHeaderLabels(
            ruleMode ? QStringList{u"Log date"_s, u"Source"_s, u"Author"_s,
                                   u"Outcome"_s, u"Message"_s}
                     : QStringList{u"Log date"_s, u"Source"_s, u"Author"_s,
                                   u"Message"_s});
        this->results_->header()->resizeSection(0, 100);
        this->results_->header()->resizeSection(1, 150);
        this->results_->header()->resizeSection(2, 100);
        this->results_->header()->setStretchLastSection(true);
        this->context_->setAccessibleName(u"Surrounding log lines"_s);
        this->context_->setReadOnly(true);
        this->context_->setUndoRedoEnabled(false);
        this->context_->setPlaceholderText(
            u"Select a result to see nearby log lines."_s);
        splitter->addWidget(this->results_);
        splitter->addWidget(this->context_);
        splitter->setStretchFactor(0, 3);
        splitter->setStretchFactor(1, 2);
        layout->addWidget(splitter, 1);

        this->status_->setTextFormat(Qt::PlainText);
        this->status_->setWordWrap(true);
        this->status_->setText(
            ruleMode
                ? u"Preview is local and silent. Plain logs don’t retain badges, live status, or reply metadata."_s
                : u"Search covers logs already recorded under Settings → Moderation → Logs."_s);
        layout->addWidget(this->status_);
        this->run_->setDefault(true);
        this->cancel_->setEnabled(false);
        this->cancel_->setAutoDefault(false);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        buttons->addButton(this->run_, QDialogButtonBox::ActionRole);
        buttons->addButton(this->cancel_, QDialogButtonBox::ActionRole);
        if (!ruleMode)
        {
            this->copy_ = buttons->addButton(u"Copy moment…"_s,
                                             QDialogButtonBox::ActionRole);
            this->compare_ = buttons->addButton(u"Compare this moment…"_s,
                                                QDialogButtonBox::ActionRole);
            this->copy_->setEnabled(false);
            this->compare_->setEnabled(false);
            QObject::connect(this->copy_, &QPushButton::clicked, this, [this] {
                if (const auto *hit = this->selectedHit())
                {
                    const auto rows = nearbyRows(*hit);
                    showCopyChatMoment(
                        this,
                        u"%1 · %2 · %3"_s.arg(
                            hit->line.platform, hit->line.channel,
                            hit->line.date.toString(Qt::ISODate)),
                        rows.before, hit->line.raw, rows.after);
                }
            });
            QObject::connect(this->compare_, &QPushButton::clicked, this,
                             [this] {
                                 if (const auto *hit = this->selectedHit();
                                     hit && hit->line.time.isValid())
                                 {
                                     showCompareChatMoments(this, hit->line);
                                 }
                             });
        }
        layout->addWidget(buttons);
        QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                         &QDialog::close);
        QObject::connect(this->run_, &QPushButton::clicked, this, [this] {
            this->start();
        });
        QObject::connect(this->cancel_, &QPushButton::clicked, this, [this] {
            if (this->stop_)
            {
                this->stop_->store(true, std::memory_order_relaxed);
                this->cancel_->setEnabled(false);
                this->status_->setText(u"Stopping scan…"_s);
            }
        });
        QObject::connect(this->results_, &QTreeWidget::currentItemChanged, this,
                         [this](QTreeWidgetItem *item) {
                             this->showContext(item);
                         });
        QObject::connect(this->watcher_, &QFutureWatcher<Result>::finished,
                         this, [this] {
                             this->finish();
                         });
        installMoltorinoDialogTheme(this);
        this->pattern_->setFocus();
    }

    ~HistoryPowerDialog() override
    {
        if (this->stop_)
        {
            this->stop_->store(true, std::memory_order_relaxed);
        }
    }

private:
    PreviewRule previewRule() const
    {
        return static_cast<PreviewRule>(this->kind_->currentIndex());
    }

    void updateInputHint()
    {
        if (this->ruleMode_)
        {
            const bool filter = this->previewRule() == PreviewRule::SplitFilter;
            this->pattern_->setPlaceholderText(
                filter ? u"Example: message.content contains \"GG\""_s
                       : u"Pattern to test against recorded chat"_s);
            this->sensitive_->setEnabled(!filter);
            this->alert_->setEnabled(!filter);
            return;
        }
        switch (static_cast<ContentMatch>(this->kind_->currentIndex()))
        {
            case ContentMatch::Text:
                this->pattern_->setPlaceholderText(
                    u"Any message, or type a phrase"_s);
                break;
            case ContentMatch::Link:
                this->pattern_->setPlaceholderText(
                    u"Any link, or type a domain or URL fragment"_s);
                break;
            case ContentMatch::EmoteToken:
                this->pattern_->setPlaceholderText(
                    u"Exact, case-sensitive token as written in the log"_s);
                break;
        }
    }

    void start()
    {
        if (this->stop_)
        {
            return;
        }
        Query query{
            .directory = logDirectory(),
            .from = this->first_->date(),
            .through = this->last_->date(),
            .channel = this->channel_->text().trimmed(),
            .author = this->author_->text().trimmed(),
            .timestampFormat = getSettings()->logTimestampFormat.getValue(),
            .contextRows =
                this->ruleMode_ ? DEFAULT_CONTEXT_ROWS : MAX_CONTEXT_ROWS,
        };
        const auto days = query.from.daysTo(query.through);
        if (days < 0 || days > 365)
        {
            this->status_->setText(
                u"Choose an ordered date range of up to 366 days."_s);
            return;
        }
        Evaluator evaluator;
        if (this->ruleMode_)
        {
            QString error;
            evaluator =
                buildEvaluator(this->previewRule(), this->pattern_->text(),
                               this->sensitive_->isChecked(),
                               this->alert_->isChecked(), error);
            if (!evaluator)
            {
                this->status_->setText(error);
                return;
            }
            query.chatOnly = true;
            query.sampleLimit = RULE_SAMPLE_LIMIT;
        }
        else
        {
            query.text = this->pattern_->text().trimmed();
            query.contentMatch =
                static_cast<ContentMatch>(this->kind_->currentIndex());
            if (query.contentMatch == ContentMatch::EmoteToken &&
                query.text.isEmpty())
            {
                this->status_->setText(
                    u"Enter the emote token as it appears in your logs."_s);
                return;
            }
        }
        this->form_->setEnabled(false);
        this->run_->setEnabled(false);
        this->cancel_->setEnabled(true);
        this->results_->clear();
        this->context_->clear();
        this->status_->setText(u"Reading local logs…"_s);
        this->stop_ = std::make_shared<std::atomic_bool>(false);

        this->watcher_->setFuture(QtConcurrent::run(
            [query = std::move(query), evaluator = std::move(evaluator),
             stop = this->stop_] {
                return search(query, *stop, evaluator);
            }));
    }

    void finish()
    {
        this->stop_.reset();
        this->form_->setEnabled(true);
        this->run_->setEnabled(true);
        this->cancel_->setEnabled(false);
        this->result_ = this->watcher_->result();
        const auto &response = this->result_;
        for (size_t i = 0; i < response.hits.size(); ++i)
        {
            const auto &hit = response.hits[i];
            QStringList columns{
                hit.line.date.toString(Qt::ISODate),
                u"%1 · %2"_s.arg(hit.line.platform, hit.line.channel),
                hit.line.author};
            if (this->ruleMode_)
            {
                columns.append(hit.evaluation.outcome);
            }
            columns.append(hit.line.text.simplified().left(180));
            auto *item = new QTreeWidgetItem(this->results_, columns);
            item->setData(0, Qt::UserRole, static_cast<unsigned>(i));
        }
        this->results_->setCurrentItem(this->results_->topLevelItem(0));
        QStringList summary;
        if (response.canceled)
        {
            summary.append(u"Stopped. Showing partial results."_s);
        }
        if (response.directoryUnavailable)
        {
            summary.append(u"The configured chat log folder is unavailable."_s);
        }
        else if (response.filesRead == 0 && response.unreadableFiles == 0 &&
                 !response.canceled && !response.limited)
        {
            summary.append(
                u"No daily channel logs for this date range. Check Settings → Moderation → Logs."_s);
        }
        else if (this->ruleMode_)
        {
            summary.append(
                u"%1 affected / %2 sampled · %3 overlap with existing rules · %4 daily files read."_s
                    .arg(response.affected)
                    .arg(response.samples)
                    .arg(response.overlaps)
                    .arg(response.filesRead));
            summary.append(
                u"Compares logged text and usernames only. Saved filters are compared independently of split assignments."_s);
            if (response.affected > static_cast<int>(response.hits.size()))
            {
                summary.append(u"Showing the first %1 affected lines."_s.arg(
                    response.hits.size()));
            }
        }
        else
        {
            summary.append(
                u"%1 matches · %2 daily files read. Results are grouped by newest log date."_s
                    .arg(response.hits.size())
                    .arg(response.filesRead));
        }
        if (response.sampledFileTails)
        {
            summary.append(u"Large daily logs were sampled from the end."_s);
        }
        if (response.limited && !response.canceled)
        {
            summary.append(
                u"Scan limit reached. Narrow the dates or channel for more coverage."_s);
        }
        if (response.unreadableFiles != 0 || response.longLinesSkipped != 0)
        {
            summary.append(
                u"Skipped %1 unreadable files and %2 oversized lines."_s
                    .arg(response.unreadableFiles)
                    .arg(response.longLinesSkipped));
        }
        this->status_->setText(summary.join(u' '));
    }

    void showContext(QTreeWidgetItem *item)
    {
        const auto *hit = this->hitForItem(item);
        if (this->copy_)
        {
            this->copy_->setEnabled(hit != nullptr);
            this->compare_->setEnabled(hit && hit->line.time.isValid());
        }
        if (!hit)
        {
            this->context_->clear();
            return;
        }
        QString text;
        if (this->ruleMode_)
        {
            text = hit->evaluation.outcome;
            text += hit->evaluation.overlaps.isEmpty()
                        ? u"\nNo overlap found in the compared rules."_s
                        : u"\n%1"_s.arg(hit->evaluation.overlaps);
            text += u"\n\n"_s;
        }
        if (this->ruleMode_)
        {
            text += hit->context.join(u'\n');
        }
        else
        {
            const auto rows = nearbyRows(*hit);
            QStringList visible;
            for (const auto &line : rows.before.last(std::min<qsizetype>(
                     DEFAULT_CONTEXT_ROWS, rows.before.size())))
            {
                visible.append(u"  "_s + line);
            }
            visible.append(u"→ "_s + hit->line.raw);
            for (const auto &line : rows.after.first(std::min<qsizetype>(
                     DEFAULT_CONTEXT_ROWS, rows.after.size())))
            {
                visible.append(u"  "_s + line);
            }
            text += visible.join(u'\n');
        }
        this->context_->setPlainText(text);
    }

    const Hit *hitForItem(QTreeWidgetItem *item) const
    {
        if (item == nullptr)
        {
            return nullptr;
        }
        const auto index = item->data(0, Qt::UserRole).toUInt();
        return index < this->result_.hits.size() ? &this->result_.hits[index]
                                                 : nullptr;
    }

    const Hit *selectedHit() const
    {
        return this->hitForItem(this->results_->currentItem());
    }

    const bool ruleMode_;
    QWidget *form_;
    QLineEdit *pattern_;
    QComboBox *kind_;
    QLineEdit *channel_;
    QLineEdit *author_;
    QDateEdit *first_;
    QDateEdit *last_;
    QCheckBox *sensitive_ = nullptr;
    QCheckBox *alert_ = nullptr;
    QPushButton *run_;
    QPushButton *cancel_;
    QPushButton *copy_ = nullptr;
    QPushButton *compare_ = nullptr;
    QTreeWidget *results_;
    QPlainTextEdit *context_;
    QLabel *status_;
    QFutureWatcher<Result> *watcher_;
    std::shared_ptr<std::atomic_bool> stop_;
    Result result_;
};

}  // namespace

void showGlobalLocalHistory(QWidget *parent)
{
    (new HistoryPowerDialog(parent, false))->show();
}

void showLocalRulePreview(QWidget *parent)
{
    (new HistoryPowerDialog(parent, true))->show();
}

void showCopyChatMoment(QWidget *parent, const QString &source,
                        const QStringList &before, const QString &message,
                        const QStringList &after)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(u"Copy a chat moment"_s);
    dialog->resize(660, 450);
    auto *layout = new QVBoxLayout(dialog);
    auto *info = new QLabel(source, dialog);
    info->setTextFormat(Qt::PlainText);
    info->setWordWrap(true);
    layout->addWidget(info);
    auto *choices = new QHBoxLayout;
    auto *earlier = new QSpinBox(dialog);
    auto *later = new QSpinBox(dialog);
    const auto addChoice = [&](QSpinBox *field, const QString &name,
                               qsizetype available) {
        const auto maximum =
            static_cast<int>(std::min<qsizetype>(available, MAX_CONTEXT_ROWS));
        field->setRange(0, maximum);
        field->setValue(std::min(DEFAULT_CONTEXT_ROWS, maximum));
        field->setAccessibleName(name);
        auto *label = new QLabel(name, dialog);
        label->setBuddy(field);
        choices->addWidget(label);
        choices->addWidget(field);
    };
    addChoice(earlier, u"Lines before"_s, before.size());
    addChoice(later, u"Lines after"_s, after.size());
    choices->addStretch(1);
    layout->addLayout(choices);
    auto *preview = new QPlainTextEdit(dialog);
    preview->setReadOnly(true);
    preview->setAccessibleName(u"Plain-text moment preview"_s);
    layout->addWidget(preview, 1);
    auto *status = new QLabel(u"Review the preview before copying."_s, dialog);
    layout->addWidget(status);
    const auto refresh = [=] {
        QStringList text;
        if (!source.isEmpty())
        {
            text.append(source);
            text.append(QString{});
        }
        for (const auto &line : before.last(earlier->value()))
        {
            text.append(line);
        }
        text.append(u"→ "_s + message);
        for (const auto &line : after.first(later->value()))
        {
            text.append(line);
        }
        preview->setPlainText(text.join(u'\n'));
        status->setText(u"Review the preview before copying."_s);
    };
    QObject::connect(earlier, &QSpinBox::valueChanged, dialog, refresh);
    QObject::connect(later, &QSpinBox::valueChanged, dialog, refresh);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *copy =
        buttons->addButton(u"Copy moment"_s, QDialogButtonBox::ActionRole);
    QObject::connect(copy, &QPushButton::clicked, dialog, [preview, status] {
        crossPlatformCopy(preview->toPlainText());
        status->setText(u"Moment copied."_s);
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::close);
    layout->addWidget(buttons);
    refresh();
    installMoltorinoDialogTheme(dialog);
    dialog->show();
}

}  // namespace chatterino
