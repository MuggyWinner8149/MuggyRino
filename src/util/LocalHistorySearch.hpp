// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QTime>

#include <atomic>
#include <functional>
#include <optional>
#include <vector>

namespace chatterino::localhistory {

enum class ContentMatch { Text, Link, EmoteToken };

inline constexpr int DEFAULT_CONTEXT_ROWS = 3;
inline constexpr int MAX_CONTEXT_ROWS = 8;

// These bounds represent the date and clock printed in the logs. UTC is
// used as a neutral clock so adding an offset also works across midnight.
struct LogTimeWindow {
    QDateTime first;
    QDateTime last;
};

struct Query {
    QString directory;
    QDate from;
    QDate through;
    QString channel;
    QString author;
    QString text;
    ContentMatch contentMatch = ContentMatch::Text;
    bool chatOnly = false;
    int sampleLimit = 0;
    QString platform;
    bool exactChannel = false;
    QString timestampFormat;
    std::optional<LogTimeWindow> printedTime;
    int contextRows = DEFAULT_CONTEXT_ROWS;
};

struct Line {
    QString platform;
    QString channel;
    QDate date;
    QString author;
    QString text;
    QString raw;
    QTime time;
};

struct Evaluation {
    QString outcome;
    QString overlaps;
    bool affected = false;
};

struct Hit {
    Line line;
    QStringList context;
    Evaluation evaluation;
};

struct Result {
    std::vector<Hit> hits;
    int filesRead = 0;
    int unreadableFiles = 0;
    int longLinesSkipped = 0;
    int unparsedTimestamps = 0;
    int samples = 0;
    int affected = 0;
    int overlaps = 0;
    bool canceled = false;
    bool limited = false;
    bool sampledFileTails = false;
    bool directoryUnavailable = false;
};

using Evaluator = std::function<Evaluation(const Line &)>;

struct LogTailPage {
    QByteArray bytes;
    qint64 begin = 0;
    qint64 end = 0;
    bool skippedLongLine = false;
    QString error;
};

struct ArchiveCursor {
    QDate date;
    qint64 end = -1;
    bool operator==(const ArchiveCursor &) const = default;
};

struct ArchiveSpan {
    qint64 begin;
    qint64 end;
};

struct ArchivePage {
    QStringList lines;
    QList<QDateTime> timestamps;
    QList<ArchiveSpan> spans;
    QDate date;
    std::optional<ArchiveCursor> earlier;
    std::optional<ArchiveCursor> later;
    bool skippedUntimedLines = false;
    QString error;
};

LogTailPage readLogTailPage(const QString &path, qint64 end);
ArchivePage readEarlierArchivePage(Query query, const QDateTime &oldestLive,
                                   std::optional<ArchiveCursor> cursor,
                                   bool includeBoundary = false);
ArchivePage readLaterArchivePage(Query query, const QDateTime &oldestLive,
                                 ArchiveCursor cursor);

Result search(const Query &query, const std::atomic_bool &cancel,
              const Evaluator &evaluate = {});

}  // namespace chatterino::localhistory
