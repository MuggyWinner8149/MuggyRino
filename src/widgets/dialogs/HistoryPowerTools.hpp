// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace chatterino {

namespace localhistory {
struct Line;
}

void showGlobalLocalHistory(QWidget *parent);
void showLocalRulePreview(QWidget *parent);
void showCompareChatMoments(QWidget *parent);
void showCompareChatMoments(QWidget *parent, const localhistory::Line &initial);
// The rows on either side of message are in chronological display order.
void showCopyChatMoment(QWidget *parent, const QString &source,
                        const QStringList &before, const QString &message,
                        const QStringList &after);

}  // namespace chatterino
