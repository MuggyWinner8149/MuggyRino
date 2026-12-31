// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "common/ChatReadingPosition.hpp"
#include "util/LocalHistorySearch.hpp"

#include <QFutureWatcher>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace chatterino {

class RecordedChatView final : public QWidget
{
    Q_OBJECT

public:
    RecordedChatView(localhistory::Query query, QDateTime oldestLive,
                     const QFont &font, const QColor &background,
                     const QColor &textColor, QWidget *parent,
                     std::optional<ChatReadingPosition> resume = {});
    void scrollPage(bool earlier);
    void scrollToNewest();
    void scrollToReadingSpot();
    std::optional<ChatReadingPosition> readingPosition() const;

Q_SIGNALS:
    void jumpToLive();
    void returnToChat();
    void initialPageReady(bool hasHistory);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Direction { Earlier, Later };

    void loadPage(Direction direction);
    void showPage();
    void insertPage(const localhistory::ArchivePage &page, bool earlier);
    void trimPages(bool keptEarlier);
    bool scrollPastEdge(bool earlier);

    localhistory::Query query_;
    QDateTime oldestLive_;
    std::optional<ChatReadingPosition> resume_;
    std::optional<ChatReadingPosition> initialReadingPosition_;
    QDate firstShownDate_;
    QDate lastShownDate_;
    std::optional<localhistory::ArchiveCursor> earlierCursor_;
    std::optional<localhistory::ArchiveCursor> laterCursor_;
    Direction direction_ = Direction::Earlier;
    bool firstPage_ = true;
    bool loading_ = false;
    QLabel *status_;
    QPushButton *earlier_;
    QPushButton *later_;
    QPlainTextEdit *messages_;
    QFutureWatcher<localhistory::ArchivePage> watcher_;
};

}  // namespace chatterino
