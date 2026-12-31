// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/splits/RecordedChatView.hpp"

#include "singletons/Settings.hpp"
#include "widgets/layout/FlowLayout.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QtConcurrentRun>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <memory>

namespace chatterino {
namespace {

class RecordedLine : public QTextBlockUserData
{
public:
    RecordedLine(QDate date, QDateTime time, localhistory::ArchiveSpan span)
        : date(date)
        , time(std::move(time))
        , span(span)
    {
    }

    QDate date;
    QDateTime time;
    localhistory::ArchiveSpan span;
};

QByteArray lineDigest(const QString &line)
{
    return QCryptographicHash::hash(line.toUtf8(), QCryptographicHash::Sha256);
}

std::optional<ChatReadingPosition> positionOf(const QTextBlock &block)
{
    const auto *line = static_cast<RecordedLine *>(block.userData());
    if (!line || !line->time.isValid())
    {
        return {};
    }
    return ChatReadingPosition{
        {}, line->time, line->span.end, lineDigest(block.text())};
}

QTextBlock edgeLine(QTextDocument *document, bool first)
{
    auto block = first ? document->firstBlock() : document->lastBlock();
    while (block.isValid() && !block.userData())
    {
        block = first ? block.next() : block.previous();
    }
    return block;
}

void restoreLine(QPlainTextEdit *messages, const QTextBlock &target,
                 int lineInBlock)
{
    if (!target.isValid())
    {
        return;
    }
    auto *document = messages->document();
    for (auto block = document->firstBlock();
         block.isValid() && block.position() <= target.position();
         block = block.next())
    {
        document->documentLayout()->blockBoundingRect(block);
    }
    messages->verticalScrollBar()->setValue(
        target.firstLineNumber() +
        std::clamp(lineInBlock, 0, std::max(0, target.lineCount() - 1)));
}

QString gapLabel(QDate earlier, QDate later)
{
    if (!earlier.isValid() || !later.isValid() || earlier.daysTo(later) <= 1)
    {
        return {};
    }
    const auto from = earlier.addDays(1);
    const auto through = later.addDays(-1);
    const auto dates = from == through
                           ? from.toString(Qt::ISODate)
                           : RecordedChatView::tr("%1 through %2")
                                 .arg(from.toString(Qt::ISODate),
                                      through.toString(Qt::ISODate));
    return RecordedChatView::tr("Gap in saved chat · %1").arg(dates);
}

}  // namespace

RecordedChatView::RecordedChatView(localhistory::Query query,
                                   QDateTime oldestLive, const QFont &font,
                                   const QColor &background,
                                   const QColor &textColor, QWidget *parent,
                                   std::optional<ChatReadingPosition> resume)
    : QWidget(parent)
    , query_(std::move(query))
    , oldestLive_(std::move(oldestLive))
    , resume_(std::move(resume))
    , status_(new QLabel(this))
    , earlier_(new QPushButton(tr("Earlier"), this))
    , later_(new QPushButton(tr("Later"), this))
    , messages_(new QPlainTextEdit(this))
{
    this->setObjectName(QStringLiteral("recordedChatView"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    this->status_->setWordWrap(true);
    layout->addWidget(this->status_);
    auto *actions = new FlowLayout(FlowLayout::Options{0, 6, 4});
    actions->addWidget(this->earlier_);
    actions->addWidget(this->later_);
    this->later_->hide();
    auto *live = new QPushButton(tr("Jump to Live"), this);
    actions->addWidget(live);
    layout->addLayout(actions);
    layout->addWidget(this->messages_, 1);

    this->messages_->setReadOnly(true);
    this->messages_->setCenterOnScroll(this->resume_.has_value());
    this->messages_->setFont(font);
    this->messages_->setFrameShape(QFrame::NoFrame);
    this->messages_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    this->messages_->setStyleSheet(
        QStringLiteral("QPlainTextEdit { background: %1; color: %2; }")
            .arg(background.name(), textColor.name()));
    this->messages_->setAccessibleName(tr("Recorded chat messages"));
    this->messages_->setAccessibleDescription(
        tr("Scroll up for earlier saved messages and down for newer saved "
           "messages. Keep scrolling down to return to chat."));
    this->setFocusProxy(this->messages_);
    this->messages_->installEventFilter(this);
    this->messages_->viewport()->installEventFilter(this);
    this->messages_->setSizePolicy(QSizePolicy::Expanding,
                                   QSizePolicy::Expanding);

    connect(live, &QPushButton::clicked, this, &RecordedChatView::jumpToLive);
    connect(this->earlier_, &QPushButton::clicked, this, [this] {
        this->initialReadingPosition_.reset();
        this->loadPage(Direction::Earlier);
    });
    connect(this->later_, &QPushButton::clicked, this, [this] {
        this->initialReadingPosition_.reset();
        this->loadPage(Direction::Later);
    });
    connect(&this->watcher_,
            &QFutureWatcher<localhistory::ArchivePage>::finished, this,
            &RecordedChatView::showPage);
    this->loadPage(Direction::Earlier);
}

void RecordedChatView::loadPage(Direction direction)
{
    const auto cursor = direction == Direction::Earlier ? this->earlierCursor_
                                                        : this->laterCursor_;
    if (this->loading_ || (!this->firstPage_ && !cursor))
    {
        return;
    }
    this->loading_ = true;
    this->direction_ = direction;
    this->earlier_->setEnabled(false);
    this->later_->setEnabled(false);
    this->status_->setText(tr("Loading recorded chat…"));
    this->watcher_.setFuture(
        QtConcurrent::run([query = this->query_, oldest = this->oldestLive_,
                           cursor, resume = this->resume_, direction] {
            if (direction == Direction::Later)
            {
                return localhistory::readLaterArchivePage(query, oldest,
                                                          *cursor);
            }
            if (resume && !cursor && resume->archiveEnd > 0 &&
                !resume->archiveDigest.isEmpty())
            {
                auto page = localhistory::readEarlierArchivePage(
                    query, resume->timestamp,
                    localhistory::ArchiveCursor{resume->timestamp.date(),
                                                resume->archiveEnd},
                    true);
                if (!page.lines.isEmpty() &&
                    page.spans.back().end == resume->archiveEnd &&
                    page.timestamps.back() == resume->timestamp &&
                    lineDigest(page.lines.back()) == resume->archiveDigest)
                {
                    return page;
                }
            }
            return localhistory::readEarlierArchivePage(
                query, resume ? resume->timestamp : oldest, cursor,
                resume.has_value());
        }));
}

void RecordedChatView::insertPage(const localhistory::ArchivePage &page,
                                  bool earlier)
{
    auto *document = this->messages_->document();
    QTextCursor cursor(document);
    const bool sameDate =
        page.date == (earlier ? this->firstShownDate_ : this->lastShownDate_);
    QString prefix;
    QString suffix;
    if (earlier)
    {
        suffix = u'\n';
        if (sameDate &&
            document->firstBlock().text() == page.date.toString(Qt::ISODate))
        {
            cursor.movePosition(QTextCursor::NextBlock);
        }
        if (!sameDate)
        {
            const auto nextDate = this->firstShownDate_.isValid()
                                      ? this->firstShownDate_
                                  : this->resume_ ? QDate{}
                                                  : this->oldestLive_.date();
            const auto gap = gapLabel(page.date, nextDate);
            if (!gap.isEmpty())
            {
                suffix += u'\n' + gap + u'\n';
            }
            else if (!document->isEmpty())
            {
                suffix += u'\n';
            }
        }
    }
    else
    {
        cursor.movePosition(QTextCursor::End);
        if (!document->lastBlock().text().isEmpty())
        {
            prefix += u'\n';
        }
        if (!sameDate && !document->isEmpty())
        {
            prefix += u'\n';
            const auto gap = gapLabel(this->lastShownDate_, page.date);
            if (!gap.isEmpty())
            {
                prefix += gap + u'\n';
            }
        }
    }
    if (!sameDate)
    {
        prefix += page.date.toString(Qt::ISODate) + u'\n';
    }
    const auto firstRow = cursor.position() + prefix.size();
    cursor.insertText(prefix + page.lines.join(u'\n') + suffix);
    auto block = document->findBlock(int(firstRow));
    for (qsizetype i = 0; i < page.lines.size() && block.isValid(); ++i)
    {
        block.setUserData(new RecordedLine(page.date, page.timestamps.at(i),
                                           page.spans.at(i)));
        block = block.next();
    }
}

void RecordedChatView::trimPages(bool keptEarlier)
{
    constexpr int MAX_LOADED_BLOCKS = 2000;
    auto *document = this->messages_->document();
    const auto overflow = document->blockCount() - MAX_LOADED_BLOCKS;
    if (overflow > 0)
    {
        QTextCursor trim(document);
        if (keptEarlier)
        {
            const auto end = document->findBlockByNumber(MAX_LOADED_BLOCKS);
            trim.setPosition(end.position() - 1);
            trim.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
            trim.removeSelectedText();
        }
        else
        {
            const auto start = document->findBlockByNumber(overflow);
            const auto *line = static_cast<RecordedLine *>(start.userData());
            std::unique_ptr<RecordedLine> first;
            if (line)
            {
                first = std::make_unique<RecordedLine>(line->date, line->time,
                                                       line->span);
            }
            trim.setPosition(start.position(), QTextCursor::KeepAnchor);
            trim.removeSelectedText();
            document->firstBlock().setUserData(first.release());
        }
    }
    const auto first = edgeLine(document, true);
    const auto last = edgeLine(document, false);
    if (first.isValid() && last.isValid())
    {
        const auto *firstLine = static_cast<RecordedLine *>(first.userData());
        const auto *lastLine = static_cast<RecordedLine *>(last.userData());
        this->firstShownDate_ = firstLine->date;
        this->lastShownDate_ = lastLine->date;
        if (overflow > 0 && keptEarlier)
        {
            this->laterCursor_ =
                localhistory::ArchiveCursor{lastLine->date, lastLine->span.end};
        }
        if (overflow > 0 && !keptEarlier)
        {
            this->earlierCursor_ = localhistory::ArchiveCursor{
                firstLine->date, firstLine->span.begin};
        }
    }
}

void RecordedChatView::showPage()
{
    const auto page = this->watcher_.result();
    this->loading_ = false;
    const bool initialPage = this->firstPage_;
    const bool earlier = this->direction_ == Direction::Earlier;
    if (initialPage && this->resume_ && page.lines.isEmpty() && page.earlier &&
        page.earlier != this->earlierCursor_ && page.error.isEmpty())
    {
        this->earlierCursor_ = page.earlier;
        this->loadPage(Direction::Earlier);
        return;
    }

    auto *document = this->messages_->document();
    auto *scroll = this->messages_->verticalScrollBar();
    if (earlier)
    {
        this->earlierCursor_ = page.earlier;
        if (initialPage)
        {
            this->laterCursor_ = page.later;
        }
    }
    else
    {
        this->laterCursor_ = page.later;
    }

    if (!page.lines.isEmpty())
    {
        auto anchorBlock = document->findBlockByLineNumber(scroll->value());
        int lineInBlock = scroll->value() - anchorBlock.firstLineNumber();
        if (earlier && page.date == this->firstShownDate_ &&
            anchorBlock == document->firstBlock() && !anchorBlock.userData() &&
            anchorBlock.next().isValid())
        {
            anchorBlock = anchorBlock.next();
            lineInBlock = 0;
        }
        const QTextCursor readingSpot(anchorBlock);
        this->insertPage(page, earlier);
        this->trimPages(earlier);
        if (!initialPage && !readingSpot.isNull())
        {
            restoreLine(this->messages_, readingSpot.block(), lineInBlock);
        }
    }

    this->firstPage_ = false;
    this->earlier_->setEnabled(this->earlierCursor_.has_value());
    this->later_->setVisible(this->laterCursor_.has_value());
    this->later_->setEnabled(this->laterCursor_.has_value());
    if (!page.error.isEmpty())
    {
        this->status_->setText(page.error);
    }
    else if (page.skippedUntimedLines)
    {
        this->status_->setText(
            tr("Recorded chat · some current-day lines have no usable time"));
    }
    else if (document->isEmpty())
    {
        this->status_->setText(this->earlierCursor_
                                   ? tr("More saved history is available")
                                   : tr("No earlier saved messages"));
    }
    else
    {
        this->status_->setText(this->earlierCursor_
                                   ? tr("Recorded chat")
                                   : tr("Start of recorded chat"));
    }
    if (initialPage)
    {
        Q_EMIT this->initialPageReady(!page.lines.empty() ||
                                      this->earlierCursor_.has_value());
    }
    else if (!earlier && page.lines.isEmpty() && !this->laterCursor_ &&
             page.error.isEmpty())
    {
        Q_EMIT this->returnToChat();
    }
}

std::optional<ChatReadingPosition> RecordedChatView::readingPosition() const
{
    if (this->initialReadingPosition_)
    {
        return this->initialReadingPosition_;
    }
    const auto position = this->messages_->verticalScrollBar()->value();
    auto block = this->messages_->document()->findBlockByLineNumber(position);
    for (; block.isValid(); block = block.next())
    {
        if (auto reading = positionOf(block))
        {
            return reading;
        }
    }
    return {};
}

void RecordedChatView::scrollToNewest()
{
    this->initialReadingPosition_.reset();
    auto *scroll = this->messages_->verticalScrollBar();
    scroll->setValue(scroll->maximum());
}

void RecordedChatView::scrollToReadingSpot()
{
    auto newest = edgeLine(this->messages_->document(), false);
    if (newest.isValid() && this->resume_)
    {
        this->initialReadingPosition_ = positionOf(newest);
        restoreLine(this->messages_, newest, 0);
    }
    else
    {
        this->scrollToNewest();
    }
}

void RecordedChatView::scrollPage(bool earlier)
{
    this->initialReadingPosition_.reset();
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
    if (earlier && scroll->value() == scroll->minimum() &&
        (this->earlierCursor_ || this->loading_))
    {
        this->loadPage(Direction::Earlier);
        return true;
    }
    if (!earlier && scroll->value() == scroll->maximum())
    {
        if (this->laterCursor_ || this->loading_)
        {
            this->loadPage(Direction::Later);
        }
        else
        {
            Q_EMIT this->returnToChat();
        }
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
            this->initialReadingPosition_.reset();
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
                QCoreApplication::sendEvent(
                    this->messages_->verticalScrollBar(), &reversed);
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
                    this->initialReadingPosition_.reset();
                    return this->scrollPastEdge(true);
                case Qt::Key_Down:
                case Qt::Key_PageDown:
                    this->initialReadingPosition_.reset();
                    return this->scrollPastEdge(false);
                default:
                    break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace chatterino
