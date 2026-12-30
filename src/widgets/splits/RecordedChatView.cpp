// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/splits/RecordedChatView.hpp"

#include "singletons/Settings.hpp"
#include "widgets/layout/FlowLayout.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrentRun>

#include <algorithm>

namespace chatterino {
namespace {

struct RecordedLineTime final : QTextBlockUserData {
    explicit RecordedLineTime(QDateTime time)
        : time(std::move(time))
    {
    }

    QDateTime time;
};

}  // namespace

RecordedChatView::RecordedChatView(localhistory::Query query,
                                   QDateTime oldestLive, const QFont &font,
                                   const QColor &background,
                                   const QColor &textColor, QWidget *parent,
                                   bool includeBoundary)
    : QWidget(parent)
    , query_(std::move(query))
    , oldestLive_(std::move(oldestLive))
    , includeBoundary_(includeBoundary)
    , status_(new QLabel(this))
    , earlier_(new QPushButton(tr("Earlier"), this))
    , messages_(new QPlainTextEdit(this))
{
    this->setObjectName(QStringLiteral("recordedChatView"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    this->status_->setWordWrap(true);
    layout->addWidget(this->status_);
    auto *actions = new FlowLayout(FlowLayout::Options{0, 6, 4});
    actions->addWidget(this->earlier_);
    auto *live = new QPushButton(tr("Jump to Live"), this);
    actions->addWidget(live);
    layout->addLayout(actions);
    layout->addWidget(this->messages_, 1);

    this->messages_->setReadOnly(true);
    this->messages_->setFont(font);
    this->messages_->setFrameShape(QFrame::NoFrame);
    this->messages_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    this->messages_->setStyleSheet(
        QStringLiteral("QPlainTextEdit { background: %1; color: %2; }")
            .arg(background.name(), textColor.name()));
    this->messages_->setAccessibleName(tr("Recorded chat messages"));
    this->messages_->setAccessibleDescription(
        tr("Scroll up for earlier saved messages. Scroll past the newest saved message to return to chat."));
    this->setFocusProxy(this->messages_);
    this->messages_->installEventFilter(this);
    this->messages_->viewport()->installEventFilter(this);
    this->messages_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    connect(live, &QPushButton::clicked, this, &RecordedChatView::jumpToLive);
    connect(this->earlier_, &QPushButton::clicked, this, &RecordedChatView::loadEarlier);
    connect(&this->watcher_, &QFutureWatcher<localhistory::ArchivePage>::finished,
            this, &RecordedChatView::showPage);
    this->loadEarlier();
}

void RecordedChatView::loadEarlier()
{
    if (this->loading_ || (!this->firstPage_ && !this->cursor_))
    {
        return;
    }
    this->loading_ = true;
    this->earlier_->setEnabled(false);
    this->status_->setText(tr("Loading recorded chat…"));
    this->watcher_.setFuture(QtConcurrent::run(
        [query = this->query_, before = this->oldestLive_, cursor = this->cursor_,
         includeBoundary = this->includeBoundary_] {
            return localhistory::readEarlierArchivePage(query, before, cursor,
                                                        includeBoundary);
        }));
}

void RecordedChatView::showPage()
{
    const auto page = this->watcher_.result();
    this->loading_ = false;
    const bool initialPage = this->firstPage_;
    auto *scroll = this->messages_->verticalScrollBar();
    auto *document = this->messages_->document();
    if (!page.lines.empty())
    {
        const bool sameDate = page.date == this->firstShownDate_;
        auto anchorBlock = document->findBlockByLineNumber(scroll->value());
        int lineInBlock = scroll->value() - anchorBlock.firstLineNumber();
        if (sameDate && anchorBlock == document->firstBlock() &&
            anchorBlock.next().isValid())
        {
            // Keep the first message in view when inserting into the same day.
            anchorBlock = anchorBlock.next();
            lineInBlock = 0;
        }
        const QTextCursor readingSpot(anchorBlock);
        QTextCursor cursor(document);
        auto text = page.lines.join(u'\n') + u'\n';
        if (sameDate)
        {
            cursor.movePosition(QTextCursor::NextBlock);
        }
        else
        {
            text.prepend(page.date.toString(Qt::ISODate) + u'\n');
            const auto nextDate = this->firstShownDate_.isValid()
                                      ? this->firstShownDate_
                                      : this->oldestLive_.date();
            if (nextDate.isValid() && page.date.daysTo(nextDate) > 1)
            {
                const auto from = page.date.addDays(1);
                const auto through = nextDate.addDays(-1);
                const auto dates = from == through
                                       ? from.toString(Qt::ISODate)
                                       : tr("%1 through %2")
                                             .arg(from.toString(Qt::ISODate),
                                                  through.toString(Qt::ISODate));
                text.append(u'\n' + tr("Gap in saved chat · %1").arg(dates) + u'\n');
            }
            else if (!document->isEmpty())
            {
                text.append(u'\n');
            }
            this->firstShownDate_ = page.date;
        }
        const auto insertionPoint = cursor.position();
        cursor.insertText(text);
        auto timestampBlock = document->findBlock(insertionPoint);
        if (!sameDate)
        {
            timestampBlock = timestampBlock.next();
        }
        for (const auto &time : page.timestamps)
        {
            if (!timestampBlock.isValid())
            {
                break;
            }
            if (time.isValid())
            {
                timestampBlock.setUserData(new RecordedLineTime(time));
            }
            timestampBlock = timestampBlock.next();
        }
        constexpr int MAX_LOADED_BLOCKS = 2000;
        if (document->blockCount() > MAX_LOADED_BLOCKS)
        {
            const auto end = document->findBlockByNumber(MAX_LOADED_BLOCKS);
            QTextCursor tail(document);
            tail.setPosition(end.position() - 1);
            tail.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
            tail.removeSelectedText();
        }
        if (!initialPage && !readingSpot.isNull())
        {
            const auto target = readingSpot.block();
            // Qt scrolls in visual lines, so the preceding blocks must
            // include their wrapped lines before we restore the cursor.
            for (auto block = document->firstBlock();
                 block.isValid() && block.position() <= target.position();
                 block = block.next())
            {
                document->documentLayout()->blockBoundingRect(block);
            }
            scroll->setValue(target.firstLineNumber() +
                             std::clamp(lineInBlock, 0, std::max(0, target.lineCount() - 1)));
        }
    }

    this->firstPage_ = false;
    this->cursor_ = page.earlier;
    this->earlier_->setEnabled(this->cursor_.has_value());
    if (!page.error.isEmpty())
    {
        this->status_->setText(page.error);
    }
    else if (page.skippedUntimedLines)
    {
        this->status_->setText(tr("Recorded chat · some current-day lines have no usable time"));
    }
    else if (this->messages_->document()->isEmpty())
    {
        this->status_->setText(this->cursor_ ? tr("More saved history is available")
                                             : tr("No earlier saved messages"));
    }
    else
    {
        this->status_->setText(this->cursor_ ? tr("Recorded chat")
                                             : tr("Start of recorded chat"));
    }
    if (initialPage)
    {
        Q_EMIT this->initialPageReady(!page.lines.empty() ||
                                      this->cursor_.has_value());
    }
}

QDateTime RecordedChatView::readingTime() const
{
    const auto position = this->messages_->verticalScrollBar()->value();
    auto block = this->messages_->document()->findBlockByLineNumber(position);
    for (; block.isValid(); block = block.next())
    {
        if (const auto *data = static_cast<RecordedLineTime *>(block.userData()))
        {
            return data->time;
        }
    }
    return {};
}

void RecordedChatView::scrollToNewest()
{
    auto *scroll = this->messages_->verticalScrollBar();
    scroll->setValue(scroll->maximum());
}

void RecordedChatView::scrollPage(bool earlier)
{
    if (!this->scrollPastEdge(earlier))
    {
        this->messages_->verticalScrollBar()->triggerAction(
            earlier ? QAbstractSlider::SliderPageStepSub
                    : QAbstractSlider::SliderPageStepAdd);
    }
}

bool RecordedChatView::scrollPastEdge(bool earlier)
{
    const auto *scroll = this->messages_->verticalScrollBar();
    if (earlier && scroll->value() == scroll->minimum() && this->cursor_)
    {
        this->loadEarlier();
        return true;
    }
    if (!earlier && scroll->value() == scroll->maximum())
    {
        Q_EMIT this->returnToChat();
        return true;
    }
    return false;
}

bool RecordedChatView::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Wheel)
    {
        const auto *wheel = static_cast<QWheelEvent *>(event);
        const int delta = wheel->pixelDelta().y() == 0
                              ? wheel->angleDelta().y()
                              : wheel->pixelDelta().y();
        const bool reverse = getSettings()->reverseChatScrolling.getValue();
        if (delta != 0 && !wheel->modifiers().testFlag(Qt::ControlModifier))
        {
            if (wheel->phase() != Qt::ScrollMomentum &&
                this->scrollPastEdge((delta > 0) != reverse))
            {
                return true;
            }
            if (reverse)
            {
                QWheelEvent reversed(wheel->position(), wheel->globalPosition(),
                                     -wheel->pixelDelta(), -wheel->angleDelta(),
                                     wheel->buttons(), wheel->modifiers(),
                                     wheel->phase(), wheel->inverted(),
                                     wheel->source(), wheel->pointingDevice());
                QCoreApplication::sendEvent(this->messages_->verticalScrollBar(),
                                            &reversed);
                return true;
            }
        }
    }
    if (event->type() == QEvent::KeyPress)
    {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() == Qt::NoModifier)
        {
            switch (key->key())
            {
                case Qt::Key_Up:
                case Qt::Key_PageUp:
                    return this->scrollPastEdge(true);
                case Qt::Key_Down:
                case Qt::Key_PageDown:
                    return this->scrollPastEdge(false);
                default:
                    break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace chatterino
