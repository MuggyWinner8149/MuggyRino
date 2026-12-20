// SPDX-FileCopyrightText: 2020 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/Clipboard.hpp"

#include "common/Version.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QSysInfo>

namespace chatterino {

void crossPlatformCopy(const QString &text)
{
    auto *clipboard = QApplication::clipboard();

    clipboard->setText(text);

    if (clipboard->supportsSelection())
    {
        clipboard->setText(text, QClipboard::Selection);
    }
}

void copyToSelection(const QString &text)
{
    auto *clipboard = QApplication::clipboard();

    if (clipboard->supportsSelection())
    {
        clipboard->setText(text, QClipboard::Selection);
    }
}

QString getClipboardText()
{
    return QApplication::clipboard()->text();
}

QString muggyRinoIssueDetails(MuggyRinoIssue issue)
{
    QString check;
    QString result;
    switch (issue)
    {
        case MuggyRinoIssue::DownloadBlocked:
            check = QStringLiteral("Update download verification");
            result = QStringLiteral("Update blocked");
            break;
        case MuggyRinoIssue::SignedRecordBlocked:
            check = QStringLiteral("Signed update build record");
            result = QStringLiteral("Update blocked");
            break;
        case MuggyRinoIssue::PlugInReview:
            check = QStringLiteral("Approved Lua plug-in files");
            result = QStringLiteral("File review required");
            break;
        case MuggyRinoIssue::HistoryUnavailable:
            check = QStringLiteral("Twitch message history");
            result = QStringLiteral("History unavailable");
            break;
        case MuggyRinoIssue::HistoryIncomplete:
            check = QStringLiteral("Twitch message history");
            result = QStringLiteral("History may be incomplete");
            break;
    }
    return QStringLiteral(
               "MuggyRino %1\n%2\nReport time %3\nCheck · %4\nResult · %5")
        .arg(Version::instance().version(), QSysInfo::prettyProductName(),
             QDateTime::currentDateTime().toString(Qt::ISODate), check, result);
}

void copyMuggyRinoIssueDetails(MuggyRinoIssue issue)
{
    crossPlatformCopy(muggyRinoIssueDetails(issue));
}

}
