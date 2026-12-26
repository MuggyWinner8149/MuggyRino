// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/splits/RecordedChatView.hpp"

#include "singletons/Settings.hpp"

#include <QHBoxLayout>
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
    auto *header = new QHBoxLayout;
    header->addWidget(this->status_, 1);
    this->status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    this->status_->setWordWrap(true);
    header->addWidget(this->earlier_);
    auto *live = new QPushButton(tr("Jump to Live"), this);
    header->addWidget(live);
    layout->addLayout(header);
    layout->addWidget(this->messages_, 1);

    this->messages_->setReadOnly(true);
    this->messages_->setFont(font);
    this->messages_->setFrameShape(QFrame::NoFrame);
    this->messages_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    this->messages_->setStyleSheet(
        QStringLiteral("QPlainTextEdit { background: %1; color: %2; }")
            .arg(background.name(), textColor.name()));
    this->messages_->setAccessibleName(tr("Recorded chat messages"));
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
    if (this->watcher_.isRunning() || (!this->firstPage_ && !this->cursor_))
    {
        return;
    }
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
    const bool initialPage = this->firstPage_;
    auto *scroll = this->messages_->verticalScrollBar();
    const int anchor = scroll->value();
    const int maximum = scroll->maximum();
    if (!page.lines.empty())
    {
        QTextCursor cursor(this->messages_->document());
        auto text = page.lines.join(u'\n') + u'\n';
        if (page.date == this->firstShownDate_)
        {
            cursor.movePosition(QTextCursor::NextBlock);
        }
        else
        {
            text.prepend(page.date.toString(Qt::ISODate) + u'\n');
            if (!this->messages_->document()->isEmpty())
            {
                text.append(u'\n');
            }
            this->firstShownDate_ = page.date;
        }
        cursor.insertText(text);
        const int newAnchor = anchor + scroll->maximum() - maximum;
        constexpr int MAX_LOADED_BLOCKS = 2000;
        auto *document = this->messages_->document();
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
    auto *scroll = this->messages_->verticalScrollBar();
    if (earlier && scroll->value() == scroll->minimum())
    {
        this->loadEarlier();
        return;
    }
    scroll->triggerAction(earlier ? QAbstractSlider::SliderPageStepSub
                                 : QAbstractSlider::SliderPageStepAdd);
}

bool RecordedChatView::eventFilter(QObject *watched, QEvent *event)
{
    if (this->earlier_->isEnabled() &&
        this->messages_->verticalScrollBar()->value() ==
            this->messages_->verticalScrollBar()->minimum())
    {
        bool earlier = false;
        if (event->type() == QEvent::Wheel)
        {
            const auto *wheel = static_cast<QWheelEvent *>(event);
            const int delta = wheel->pixelDelta().y() == 0
                                  ? wheel->angleDelta().y()
                                  : wheel->pixelDelta().y();
            earlier = delta != 0 && wheel->phase() != Qt::ScrollMomentum &&
                      ((delta > 0) != getSettings()->reverseChatScrolling.getValue());
        }
        if (event->type() == QEvent::KeyPress)
        {
            const auto key = static_cast<QKeyEvent *>(event)->key();
            earlier = key == Qt::Key_PageUp || key == Qt::Key_Up;
        }
        if (earlier)
        {
            this->loadEarlier();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace chatterino
