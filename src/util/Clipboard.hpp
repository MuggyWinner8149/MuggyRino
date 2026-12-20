// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

namespace chatterino {

void crossPlatformCopy(const QString &text);

void copyToSelection(const QString &text);

QString getClipboardText();

enum class MuggyRinoIssue {
    DownloadBlocked,
    SignedRecordBlocked,
    PlugInReview,
    HistoryUnavailable,
    HistoryIncomplete,
};

QString muggyRinoIssueDetails(MuggyRinoIssue issue);
void copyMuggyRinoIssueDetails(MuggyRinoIssue issue);

}
