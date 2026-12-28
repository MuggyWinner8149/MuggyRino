// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/SearchPopup.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "controllers/filters/FilterSet.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "messages/MessageElement.hpp"
#include "messages/search/AuthorPredicate.hpp"
#include "messages/search/BadgePredicate.hpp"
#include "messages/search/ChannelPredicate.hpp"
#include "messages/search/LinkPredicate.hpp"
#include "messages/search/MessageFlagsPredicate.hpp"
#include "messages/search/RegexPredicate.hpp"
#include "messages/search/SubstringPredicate.hpp"
#include "messages/search/SubtierPredicate.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/ChannelHelpers.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/splits/Split.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>

#include <algorithm>

namespace chatterino {

ChannelPtr SearchPopup::filter(const QString &text, const QString &channelName,
                               const std::vector<MessagePtr> &snapshot)
{
    ChannelPtr channel(new Channel(channelName, Channel::Type::None));

    auto predicates = parsePredicates(text);

    for (size_t i = 0; i < snapshot.size(); ++i)
    {
        MessagePtr message = snapshot[i];

        bool accept = true;
        for (const auto &pred : predicates)
        {

            if (!pred->appliesTo(*message))
            {
                accept = false;
                break;
            }
        }

        if (accept)
        {
            auto overrideFlags = std::optional<MessageFlags>(message->flags);
            overrideFlags->set(MessageFlag::DoNotLog);

            channel->addMessage(message, MessageContext::Repost, overrideFlags);
        }
    }

    return channel;
}

SearchPopup::SearchPopup(QWidget *parent, Split *split)
    : BasePopup(BaseWindow::DisableLayoutSave, parent)
    , split_(split)
{
    this->initLayout();
    if (this->split_ && this->split_->getChannelView().hasSelection())
    {
        this->searchInput_->setText(
            this->split_->getChannelView().getSelectedText().trimmed());
        this->searchInput_->selectAll();
    }
    this->resize(400, 600);
    this->addShortcuts();

    this->themeChangedEvent();
}

void SearchPopup::addShortcuts()
{
    HotkeyController::HotkeyMap actions{
        {"search",
         [this](const std::vector<QString> &) -> QString {
             this->searchInput_->setFocus();
             this->searchInput_->selectAll();
             return "";
         }},
        {"delete",
         [this](const std::vector<QString> &) -> QString {
             this->close();
             return "";
         }},

        {"reject", nullptr},
        {"accept", nullptr},
        {"openTab", nullptr},
        {"scrollPage", nullptr},
    };

    this->shortcuts_ = getApp()->getHotkeys()->shortcutsForCategory(
        HotkeyCategory::PopupWindow, actions, this);
}

void SearchPopup::addChannel(ChannelView &channel)
{
    if (this->searchChannels_.empty())
    {
        this->channelView_->setSourceChannel(channel.underlyingChannel());
        this->channelName_ = channel.underlyingChannel()->getName();
    }
    else if (this->searchChannels_.size() == 1)
    {
        this->channelView_->setSourceChannel(
            std::make_shared<Channel>("multichannel", Channel::Type::None));

        auto flags = this->channelView_->getFlags();
        flags.set(MessageElementFlag::ChannelName);
        flags.unset(MessageElementFlag::ModeratorTools);
        this->channelView_->setOverrideFlags(flags);
    }

    this->searchChannels_.append(&channel);

    this->updateWindowTitle();
}

void SearchPopup::goToMessage(const MessagePtr &message)
{
    for (const auto &view : this->searchChannels_)
    {
        if (!view)
        {
            continue;
        }
        const auto type = view->underlyingChannel()->getType();
        if (type == Channel::Type::TwitchMentions ||
            type == Channel::Type::TwitchAutomod)
        {
            getApp()->getWindows()->scrollToMessage(message);
            return;
        }

        if (view->scrollToMessage(message))
        {
            return;
        }
    }
}

ChannelView *SearchPopup::sourceViewForMessage(const MessagePtr &message) const
{
    ChannelView *fallback = nullptr;
    for (const auto &view : this->searchChannels_)
    {
        if (!view || !view->containsMessage(message))
        {
            continue;
        }

        if (view->canReplyToMessage(message))
        {
            return view.data();
        }
        if (fallback == nullptr)
        {
            fallback = view.data();
        }
    }
    return fallback;
}

bool SearchPopup::canReplyToMessage(const MessagePtr &message) const
{
    const auto *view = this->sourceViewForMessage(message);
    return view != nullptr && view->canReplyToMessage(message);
}

bool SearchPopup::replyToMessage(const MessagePtr &message)
{
    auto *view = this->sourceViewForMessage(message);
    if (view == nullptr || !view->replyToMessage(message))
    {
        return false;
    }

    this->close();
    return true;
}

ChannelPtr SearchPopup::sourceChannelForMessage(const MessagePtr &message) const
{
    const auto *view = this->sourceViewForMessage(message);
    if (view == nullptr)
    {
        return Channel::getEmpty();
    }
    return view->inferChannel(
        *message, ChannelView::InferChannel::SourceChannelIfAvailable);
}

void SearchPopup::goToMessageId(const QString &messageId)
{
    for (const auto &view : this->searchChannels_)
    {
        if (view && view->scrollToMessageId(messageId))
        {
            return;
        }
    }
}

void SearchPopup::updateWindowTitle()
{
    QString historyName;

    if (this->searchChannels_.size() > 1)
    {
        this->setWindowTitle("Searching all open tabs");
        this->searchInput_->setPlaceholderText("Search all open tabs");
        return;
    }
    else if (this->channelName_ == "/automod")
    {
        historyName = "automod";
    }
    else if (this->channelName_ == "/mentions")
    {
        historyName = "mentions";
    }
    else if (this->channelName_ == "/whispers")
    {
        historyName = "whispers";
    }
    else if (this->channelName_.isEmpty())
    {
        historyName = "<empty>'s";
    }
    else
    {
        historyName = QString("%1's").arg(this->channelName_);
    }
    this->setWindowTitle("Searching in " + historyName + " history");
    this->searchInput_->setPlaceholderText("Type to search");
}

void SearchPopup::showEvent(QShowEvent *e)
{
    this->search();
    if (auto *parent = this->parentWidget();
        parent != nullptr && !this->testAttribute(Qt::WA_Moved))
    {
        auto *owner = parent->window();
        const auto position =
            owner->geometry().center() - this->rect().center();
        const auto screenOrigin =
            owner->screen()->availableGeometry().topLeft();

        this->moveTo(QPoint(std::max(position.x(), screenOrigin.x()),
                            std::max(position.y(), screenOrigin.y())),
                     widgets::BoundsChecking::DesiredPosition);
    }
    BaseWindow::showEvent(e);
}

bool SearchPopup::eventFilter(QObject *object, QEvent *event)
{
    if (object == this->searchInput_ && event->type() == QEvent::KeyPress)
    {
        QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent == QKeySequence::DeleteStartOfWord &&
            this->searchInput_->selectionLength() > 0)
        {
            this->searchInput_->backspace();
            return true;
        }
    }
    return false;
}

void SearchPopup::themeChangedEvent()
{
    BasePopup::themeChangedEvent();

    this->setPalette(getTheme()->palette);
}

void SearchPopup::search()
{
    if (this->snapshot_.size() == 0)
    {
        this->snapshot_ = this->buildSnapshot();
    }

    auto query = this->searchInput_->text();
    int activeFilters = 0;
    for (const auto *action : this->quickFilters_)
    {
        if (action->isChecked())
        {
            query += ' ' + action->data().toString();
            ++activeFilters;
        }
    }
    this->filtersButton_->setText(activeFilters == 0
                                      ? QStringLiteral("Filters")
                                      : QStringLiteral("Filters (%1)").arg(activeFilters));
    const auto results = filter(query, this->channelName_, this->snapshot_);
    this->noSearchResults_->setVisible(!query.trimmed().isEmpty() &&
                                        results->countMessages() == 0);
    this->channelView_->setChannel(results);
}

std::vector<MessagePtr> SearchPopup::buildSnapshot()
{

    if (this->searchChannels_.length() == 1)
    {
        const auto channelPtr = this->searchChannels_.at(0);
        return channelPtr ? channelPtr->channel()->getMessageSnapshot()
                          : std::vector<MessagePtr>{};
    }

    auto combinedSnapshot = std::vector<std::shared_ptr<const Message>>{};
    for (auto &channel : this->searchChannels_)
    {
        if (!channel)
        {
            continue;
        }
        ChannelView &sharedView = *channel;

        const FilterSetPtr filterSet = sharedView.getFilterSet();
        std::vector<MessagePtr> snapshot =
            sharedView.channel()->getMessageSnapshot();

        for (const auto &message : snapshot)
        {
            if (filterSet &&
                !filterSet->filter(message, sharedView.underlyingChannel()))
            {
                continue;
            }

            combinedSnapshot.push_back(message);
        }
    }

    deduplicateMessages(combinedSnapshot);

    std::sort(combinedSnapshot.begin(), combinedSnapshot.end(),
              [](MessagePtr &a, MessagePtr &b) {
                  return a->serverReceivedTime < b->serverReceivedTime;
              });

    return combinedSnapshot;
}

void SearchPopup::initLayout()
{

    {
        auto *layout1 = new QVBoxLayout(this);
        layout1->setContentsMargins(0, 0, 0, 0);
        layout1->setSpacing(0);

        {
            auto *layout2 = new QHBoxLayout();
            layout2->setContentsMargins(8, 8, 8, 8);
            layout2->setSpacing(8);

            {
                this->searchInput_ = new QLineEdit(this);
                layout2->addWidget(this->searchInput_, 1);

                this->searchInput_->setPlaceholderText("Type to search");
                this->searchInput_->setClearButtonEnabled(true);
                this->searchInput_->findChild<QAbstractButton *>()->setIcon(
                    QPixmap(":/buttons/clearSearch.png"));
                QObject::connect(this->searchInput_, &QLineEdit::textChanged,
                                 this, &SearchPopup::search);
                this->searchInput_->installEventFilter(this);
            }

            this->filtersButton_ = new QPushButton("Filters", this);
            this->filtersButton_->setToolTip(
                "Narrow the results. Messages must match each selected filter.");
            auto *filters = new QMenu(this->filtersButton_);
            this->filtersButton_->setMenu(filters);
            layout2->addWidget(this->filtersButton_);
            const auto addFilter = [&](const QString &label,
                                       const QString &query) {
                auto *action = filters->addAction(label);
                action->setCheckable(true);
                action->setData(query);
                this->quickFilters_.append(action);
                QObject::connect(action, &QAction::toggled, this,
                                 &SearchPopup::search);
            };
            addFilter("Messages with links", "has:link");
            addFilter("Replies", "is:reply");
            addFilter("Highlighted messages", "is:highlighted");
            addFilter("First messages", "is:first-msg");
            addFilter("Shared Chat", "is:shared");
            filters->addSeparator();
            filters->addAction("Clear quick filters", this, [this] {
                for (auto *action : this->quickFilters_)
                {
                    const QSignalBlocker blocker(action);
                    action->setChecked(false);
                }
                this->search();
            });

            layout1->addLayout(layout2);
        }

        {
            this->noSearchResults_ =
                new QLabel(QStringLiteral("No messages match your search."), this);
            this->noSearchResults_->setAlignment(Qt::AlignCenter);
            this->noSearchResults_->setWordWrap(true);
            this->noSearchResults_->setContentsMargins(8, 8, 8, 4);
            this->noSearchResults_->hide();
            layout1->addWidget(this->noSearchResults_);

            this->channelView_ = new ChannelView(
                this, this->split_, ChannelView::Context::Search,
                sanitizeScrollbackLimit(
                    getSettings()->scrollbackSplitLimit.getValue()));

            layout1->addWidget(this->channelView_);
        }

        this->setLayout(layout1);
    }

    this->searchInput_->setFocus();
}

std::vector<std::unique_ptr<MessagePredicate>> SearchPopup::parsePredicates(
    const QString &input)
{

    static QRegularExpression predicateRegex(
        R"lit((?<negation>[!\-])?(?:(?<name>\w+):(?<value>".+?"|[^\s]+))|[^\s]+?(?=$|\s))lit");
    static QRegularExpression trimQuotationMarksRegex(R"(^"|"$)");

    QRegularExpressionMatchIterator it = predicateRegex.globalMatch(input);

    std::vector<std::unique_ptr<MessagePredicate>> predicates;

    while (it.hasNext())
    {
        QRegularExpressionMatch match = it.next();

        QString name = match.captured("name");
        bool isNegated = !match.captured("negation").isEmpty();
        QString value = match.captured("value");
        value.remove(trimQuotationMarksRegex);

        if (name == "from")
        {
            predicates.push_back(
                std::make_unique<AuthorPredicate>(value, isNegated));
        }
        else if (name == "badge")
        {
            predicates.push_back(
                std::make_unique<BadgePredicate>(value, isNegated));
        }
        else if (name == "subtier")
        {
            predicates.push_back(
                std::make_unique<SubtierPredicate>(value, isNegated));
        }
        else if (name == "has" && value == "link")
        {
            predicates.push_back(std::make_unique<LinkPredicate>(isNegated));
        }
        else if (name == "in")
        {
            predicates.push_back(
                std::make_unique<ChannelPredicate>(value, isNegated));
        }
        else if (name == "is")
        {
            predicates.push_back(
                std::make_unique<MessageFlagsPredicate>(value, isNegated));
        }
        else if (name == "regex")
        {
            predicates.push_back(
                std::make_unique<RegexPredicate>(value, isNegated));
        }
        else
        {
            predicates.push_back(
                std::make_unique<SubstringPredicate>(match.captured()));
        }
    }

    return predicates;
}

}
