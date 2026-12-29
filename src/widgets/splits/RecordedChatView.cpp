// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/splits/RecordedChatView.hpp"

#include "singletons/Settings.hpp"
#include "widgets/layout/FlowLayout.hpp"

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

namespace chatterino {

RecordedChatView::RecordedChatView(localhistory::Query query,
                                   QDateTime oldestLive, const QFont &font,
                                   const QColor &background,
                                   const QColor &textColor, QWidget *parent)
    : QWidget(parent)
    , query_(std::move(query))
    , oldestLive_(std::move(oldestLive))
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
        [query = this->query_, before = this->oldestLive_, cursor = this->cursor_] {
            return localhistory::readEarlierArchivePage(query, before, cursor);
        }));
}

void RecordedChatView::showPage()
{
    const auto page = this->watcher_.result();
    this->loading_ = false;
    const bool initialPage = this->firstPage_;
    auto *scroll = this->messages_->verticalScrollBar();
    const int anchor = scroll->value();
    auto *document = this->messages_->document();
    const int previousBlocks = document->blockCount();
    if (!page.lines.empty())
    {
        QTextCursor cursor(document);
        auto text = page.lines.join(u'\n') + u'\n';
        if (page.date == this->firstShownDate_)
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
        cursor.insertText(text);
        // The scrollbar starts at a document block. Count the blocks we
        // inserted even when the previous page fit without scrolling.
        const int newAnchor = anchor + document->blockCount() - previousBlocks;
        constexpr int MAX_LOADED_BLOCKS = 2000;
        if (document->blockCount() > MAX_LOADED_BLOCKS)
        {
            const auto end = document->findBlockByNumber(MAX_LOADED_BLOCKS);
            QTextCursor tail(document);
            tail.setPosition(end.position() - 1);
            tail.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
            tail.removeSelectedText();
        }
        if (!initialPage)
        {
            scroll->setValue(newAnchor);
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
