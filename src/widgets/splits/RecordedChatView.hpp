// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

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
                     const QColor &textColor, QWidget *parent);
    void scrollPage(bool earlier);
    void scrollToNewest();

Q_SIGNALS:
    void jumpToLive();
    void initialPageReady(bool hasHistory);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void loadEarlier();
    void showPage();

    localhistory::Query query_;
    QDateTime oldestLive_;
    QDate firstShownDate_;
    std::optional<localhistory::ArchiveCursor> cursor_;
    bool firstPage_ = true;
    QLabel *status_;
    QPushButton *earlier_;
    QPlainTextEdit *messages_;
    QFutureWatcher<localhistory::ArchivePage> watcher_;
};

}  // namespace chatterino
