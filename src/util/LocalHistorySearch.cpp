// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "util/LocalHistorySearch.hpp"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTimeZone>

#include <algorithm>
#include <array>

namespace chatterino::localhistory {
namespace {

constexpr int FILE_LIMIT = 600;
constexpr int DIRECTORY_ENTRY_LIMIT = 18000;
constexpr int HIT_LIMIT = 250;
constexpr qint64 FILE_BYTES_LIMIT = 1024 * 1024;
constexpr qint64 TOTAL_BYTES_LIMIT = 32 * 1024 * 1024;
constexpr qint64 TIME_LIMIT_MS = 7000;
constexpr qsizetype LINE_BYTES_LIMIT = 8192;

struct LogFile {
    QString path;
    QString platform;
    QString channel;
    QDate date;
};

bool stop(const std::atomic_bool &cancel, const QElapsedTimer &clock,
          Result &result)
{
    if (cancel.load(std::memory_order_relaxed))
    {
        result.canceled = true;
        return true;
    }
    if (clock.elapsed() > TIME_LIMIT_MS)
    {
        result.limited = true;
        return true;
    }
    return false;
}

bool isDirectory(const QString &path)
{
    const QFileInfo info(path);
    return !info.isSymLink() && info.isDir();
}

QString decodeChannel(QStringView encoded)
{
    QString result;
    result.reserve(encoded.size());
    for (qsizetype i = 0; i < encoded.size(); ++i)
    {
        if (encoded.at(i) == u'%' && i + 4 < encoded.size())
        {
            bool valid = false;
            const auto number = encoded.sliced(i + 1, 4).toUShort(&valid, 16);
            if (valid)
            {
                result += QChar(number);
                i += 4;
                continue;
            }
        }
        result += encoded.at(i);
    }
    return result;
}

QStringView withoutChannelPrefix(QStringView channel)
{
    return channel.startsWith(u'#') || channel.startsWith(u'@')
               ? channel.sliced(1)
               : channel;
}

bool channelMatches(QStringView channel, QStringView requested, bool exact,
                    QStringView platform)
{
    requested = withoutChannelPrefix(requested);
    if (!exact)
    {
        return requested.isEmpty() ||
               channel.contains(requested, Qt::CaseInsensitive);
    }
    const auto sensitivity = platform == u"YouTube" && !channel.startsWith(u'@')
                                 ? Qt::CaseSensitive
                                 : Qt::CaseInsensitive;
    return withoutChannelPrefix(channel).compare(requested, sensitivity) == 0;
}

std::vector<LogFile> findLogs(const Query &query,
                              const std::atomic_bool &cancel,
                              const QElapsedTimer &clock, Result &result)
{
    constexpr std::array directories{
        std::pair{u"Twitch", u"Twitch"},
        std::pair{u"Kick", u"Kick"},
        std::pair{u"Youtube", u"YouTube"},
        std::pair{u"Tiktok", u"TikTok"},
    };
    std::vector<LogFile> logs;
    int visited = 0;
    for (const auto &[folder, label] : directories)
    {
        if (!query.platform.isEmpty() && query.platform != QStringView(label))
        {
            continue;
        }
        const auto platformFolder =
            QDir(query.directory).filePath(QStringView(folder).toString());
        const auto channelFolder =
            QDir(platformFolder).filePath(QStringLiteral("Channels"));
        if (!isDirectory(platformFolder) || !isDirectory(channelFolder))
        {
            continue;
        }
        QDirIterator channels(channelFolder, QDir::Dirs | QDir::NoDotAndDotDot |
                                                 QDir::NoSymLinks);
        while (channels.hasNext())
        {
            if (stop(cancel, clock, result) ||
                ++visited > DIRECTORY_ENTRY_LIMIT)
            {
                result.limited |= visited > DIRECTORY_ENTRY_LIMIT;
                return logs;
            }
            const QFileInfo channelInfo(channels.next());
            const auto stem = channelInfo.fileName();
            const auto channel = decodeChannel(stem);
            if (!channelMatches(channel, query.channel, query.exactChannel,
                                QStringView(label)))
            {
                continue;
            }
            const auto prefix = stem + u'-';
            QDirIterator files(channelInfo.absoluteFilePath(),
                               {QStringLiteral("*.log")},
                               QDir::Files | QDir::NoSymLinks);
            while (files.hasNext())
            {
                if (stop(cancel, clock, result) ||
                    ++visited > DIRECTORY_ENTRY_LIMIT)
                {
                    result.limited |= visited > DIRECTORY_ENTRY_LIMIT;
                    return logs;
                }
                const QFileInfo fileInfo(files.next());
                const auto name = fileInfo.fileName();
                if (!name.startsWith(prefix) ||
                    name.size() != prefix.size() + 14)
                {
                    continue;
                }
                const auto day =
                    QDate::fromString(name.mid(prefix.size(), 10), Qt::ISODate);
                if (!day.isValid() || day < query.from || day > query.through)
                {
                    continue;
                }
                logs.push_back({fileInfo.absoluteFilePath(),
                                QStringView(label).toString(), channel, day});
            }
        }
    }
    return logs;
}

bool printsHours(QStringView format)
{
    bool literal = false;
    for (const auto character : format)
    {
        if (character == u'\'')
        {
            literal = !literal;
        }
        else if (!literal && character == u'h')
        {
            return true;
        }
    }
    return false;
}

struct ParsedClock {
    QTime time;
    QStringView format;
};

ParsedClock parseClock(QStringView timestamp, QStringView format)
{
    if (timestamp.isEmpty() || timestamp.size() > 96)
    {
        return {};
    }
    // QDateTime accepts a date-only format and supplies midnight. That is
    // not evidence that the log recorded a clock time.
    if (printsHours(format))
    {
        if (const auto time = QTime::fromString(timestamp, format);
            time.isValid())
        {
            return {time, format};
        }
        if (const auto dateTime = QDateTime::fromString(timestamp, format);
            dateTime.isValid())
        {
            return {dateTime.time(), format};
        }
    }
    // A profile can contain old logs written with different timestamp
    // settings. Fall back to the built-in formats that retain a clock.
    constexpr std::array<QStringView, 6> formats{
        u"h:mm:ss.zzz ap", u"h:mm:ss ap", u"h:mm ap",
        u"h:mm:ss.zzz",    u"h:mm:ss",    u"h:mm",
    };
    for (const auto fallback : formats)
    {
        if (const auto time = QTime::fromString(timestamp, fallback);
            time.isValid())
        {
            return {time, fallback};
        }
    }
    return {};
}

Line parseLine(const LogFile &file, QString raw)
{
    auto body = QStringView(raw);
    if (body.startsWith(u'['))
    {
        const auto end = body.indexOf(u"] ");
        if (end >= 0)
        {
            body = body.sliced(end + 2);
        }
    }
    QString author;
    const auto colon = body.indexOf(u": ");
    if (colon > 0 && colon <= 256)
    {
        const auto name = body.first(colon);
        const auto login = name.sliced(name.lastIndexOf(u' ') + 1);
        static const QRegularExpression validLogin(
            QStringLiteral("\\A[@\\p{L}\\p{M}\\p{N}_\\-\\.]{1,100}\\z"));
        if (validLogin.matchView(login).hasMatch())
        {
            author = login.toString();
            body = body.sliced(colon + 2);
        }
    }
    auto text = body.toString();
    return {file.platform,     file.channel,    file.date,
            std::move(author), std::move(text), std::move(raw)};
}

QStringView readClock(Line &line, QStringView format)
{
    const QStringView raw(line.raw);
    if (raw.startsWith(u'['))
    {
        const auto end = raw.indexOf(u"] ");
        if (end > 1)
        {
            const auto parsed = parseClock(raw.sliced(1, end - 1), format);
            line.time = parsed.time;
            return parsed.format;
        }
    }
    return {};
}

bool contentMatches(const Line &line, const Query &query)
{
    switch (query.contentMatch)
    {
        case ContentMatch::Text:
            return query.text.isEmpty() ||
                   line.text.contains(query.text, Qt::CaseInsensitive);
        case ContentMatch::Link: {
            static const QRegularExpression linkPattern(
                QStringLiteral("\\b(?:https?://|www\\.)[^\\s<>()]+"),
                QRegularExpression::CaseInsensitiveOption);
            auto matches = linkPattern.globalMatchView(line.text);
            while (matches.hasNext())
            {
                if (matches.next().capturedView().contains(query.text,
                                                           Qt::CaseInsensitive))
                {
                    return true;
                }
            }
            return false;
        }
        case ContentMatch::EmoteToken: {
            static const QRegularExpression words(QStringLiteral("\\s+"));
            return !query.text.isEmpty() &&
                   line.text.split(words, Qt::SkipEmptyParts)
                       .contains(query.text);
        }
    }
    return false;
}

QStringList contextRows(const QByteArray &bytes, qsizetype first,
                        qsizetype last, int count)
{
    auto left = first;
    auto right = last;
    for (int i = 0; i < std::clamp(count, 0, MAX_CONTEXT_ROWS); ++i)
    {
        if (left > 0)
        {
            left = left > 1 ? bytes.lastIndexOf('\n', left - 2) + 1 : 0;
        }
        if (right < bytes.size() - 1)
        {
            const auto next = bytes.indexOf('\n', right + 1);
            right = next < 0 ? bytes.size() : next;
        }
    }
    QStringList rows;
    auto pos = left;
    while (pos <= right && pos < bytes.size())
    {
        const auto end = bytes.indexOf('\n', pos);
        const auto width = (end < 0 ? bytes.size() : qsizetype(end)) - pos;
        auto raw = QString::fromUtf8(bytes.constData() + pos,
                                     std::min<qsizetype>(width, 2048));
        if (raw.endsWith(u'\r'))
        {
            raw.chop(1);
        }
        if (width > 2048)
        {
            raw += u'…';
        }
        rows.append(
            (pos == first ? QStringLiteral("→ ") : QStringLiteral("  ")) + raw);
        if (end < 0)
        {
            break;
        }
        pos = end + 1;
    }
    return rows;
}

bool isLogMarker(QStringView line)
{
    return line.startsWith(u"# Start logging at ") ||
           line.startsWith(u"# Stop logging at ") ||
           line.startsWith(u"# Log gap ");
}

void scanFile(const LogFile &entry, const Query &query, qint64 &available,
              const std::atomic_bool &cancel, const QElapsedTimer &clock,
              const Evaluator &evaluate, Result &result)
{
    const QFileInfo info(entry.path);
    QFile file(entry.path);
    if (info.isSymLink() || !info.isFile() || !file.open(QIODevice::ReadOnly))
    {
        ++result.unreadableFiles;
        return;
    }
    const auto size = file.size();
    const auto length = std::min({size, FILE_BYTES_LIMIT, available});
    const auto skip = size - length;
    if (!file.seek(skip))
    {
        ++result.unreadableFiles;
        return;
    }
    auto bytes = file.read(length);
    if (file.error() != QFileDevice::NoError)
    {
        ++result.unreadableFiles;
        return;
    }
    ++result.filesRead;
    available -= bytes.size();
    if (skip > 0)
    {
        result.sampledFileTails = true;
        const auto first = bytes.indexOf('\n');
        if (first < 0)
        {
            return;
        }
        bytes.remove(0, first + 1);
    }

    const auto author = query.author.startsWith(u'@')
                            ? QStringView(query.author).sliced(1)
                            : QStringView(query.author);
    qsizetype end = bytes.size();
    if (end > 0 && bytes.at(end - 1) == '\n')
    {
        --end;
    }
    while (end > 0)
    {
        if (stop(cancel, clock, result))
        {
            return;
        }
        const auto start = bytes.lastIndexOf('\n', end - 1) + 1;
        auto width = end - start;
        if (width > 0 && bytes.at(end - 1) == '\r')
        {
            --width;
        }
        if (width > LINE_BYTES_LIMIT)
        {
            ++result.longLinesSkipped;
        }
        if (width > 0 && width <= LINE_BYTES_LIMIT)
        {
            auto raw = QString::fromUtf8(bytes.constData() + start, width);
            if (!isLogMarker(raw))
            {
                auto line = parseLine(entry, std::move(raw));
                if ((!query.chatOnly || !line.author.isEmpty()) &&
                    (author.isEmpty() ||
                     QStringView(line.author)
                             .compare(author, Qt::CaseInsensitive) == 0) &&
                    contentMatches(line, query))
                {
                    if (query.printedTime)
                    {
                        readClock(line, query.timestampFormat);
                        if (!line.time.isValid())
                        {
                            ++result.unparsedTimestamps;
                            end = start - 1;
                            continue;
                        }
                        const QDateTime printed(line.date, line.time,
                                                QTimeZone::UTC);
                        if (printed < query.printedTime->first ||
                            printed > query.printedTime->last)
                        {
                            end = start - 1;
                            continue;
                        }
                    }
                    auto evaluation = evaluate ? evaluate(line) : Evaluation{};
                    ++result.samples;
                    result.affected += evaluation.affected;
                    result.overlaps +=
                        evaluation.affected && !evaluation.overlaps.isEmpty();
                    if (result.hits.size() < HIT_LIMIT &&
                        (!evaluate || evaluation.affected))
                    {
                        if (!query.printedTime)
                        {
                            readClock(line, query.timestampFormat);
                        }
                        result.hits.push_back({
                            std::move(line),
                            contextRows(bytes, start, end, query.contextRows),
                            std::move(evaluation),
                        });
                    }
                    if ((!evaluate && result.hits.size() >= HIT_LIMIT) ||
                        (query.sampleLimit > 0 &&
                         result.samples >= query.sampleLimit))
                    {
                        result.limited = true;
                        return;
                    }
                }
            }
        }
        end = start - 1;
    }
}

}  // namespace

LogTailPage readLogTailPage(const QString &path, qint64 end)
{
    constexpr qint64 MAX_PAGE_BYTES = 64 * 1024;
    constexpr int MAX_PAGE_LINES = 200;
    LogTailPage page;
    const QFileInfo info(path);
    QFile file(path);
    if (info.isSymLink() || !info.isFile() || !file.open(QIODevice::ReadOnly))
    {
        page.error = QStringLiteral("This daily log is no longer available.");
        return page;
    }
    const auto size = file.size();
    if (end > size)
    {
        page.error = QStringLiteral("The log changed. Refresh to reload it.");
        return page;
    }
    end = end < 0 ? size : end;
    const auto start = std::max<qint64>(0, end - MAX_PAGE_BYTES);
    const bool startsOnNewLine =
        start == 0 || (file.seek(start - 1) && file.read(1) == "\n");
    if (!file.seek(start))
    {
        page.error = QStringLiteral("Could not open this part of the log.");
        return page;
    }
    const auto bytes = file.read(end - start);
    if (bytes.size() != end - start)
    {
        page.error = QStringLiteral("The log changed or could not be read.");
        return page;
    }

    auto offset = bytes.size() - (bytes.endsWith('\n') ? 1 : 0);
    int lines = 0;
    while (lines < MAX_PAGE_LINES && offset > 0)
    {
        offset = bytes.lastIndexOf('\n', offset - 1);
        lines += offset >= 0;
    }
    qsizetype first = lines == MAX_PAGE_LINES ? offset + 1 : 0;
    if (first == 0 && !startsOnNewLine)
    {
        const auto delimiter = bytes.indexOf('\n');
        page.skippedLongLine = delimiter < 0 || delimiter == bytes.size() - 1;
        first = page.skippedLongLine ? bytes.size() : delimiter + 1;
    }
    page.begin = page.skippedLongLine ? start : start + first;
    page.end = end;
    page.bytes = bytes.mid(first);
    return page;
}

namespace {

template <class Visitor>
void visitArchiveRows(const LogTailPage &bytes, Visitor visit)
{
    qsizetype start = 0;
    // A logger can be interrupted mid-row. Leave the unfinished line for a
    // later read instead of showing or saving a bookmark into partial text.
    for (auto end = bytes.bytes.indexOf('\n', start); end >= 0;
         end = bytes.bytes.indexOf('\n', start))
    {
        auto line = QString::fromUtf8(
            QByteArrayView(bytes.bytes).sliced(start, end - start));
        if (line.endsWith(u'\r'))
        {
            line.chop(1);
        }
        if (!line.isEmpty() && !isLogMarker(line))
        {
            visit(std::move(line),
                  ArchiveSpan{bytes.begin + start, bytes.begin + end + 1});
        }
        start = end + 1;
    }
}

void appendArchiveRows(ArchivePage &page, const LogFile &entry,
                       const LogTailPage &bytes, const Query &query,
                       const QDateTime &boundary, bool includeBoundary)
{
    QStringView cutoffFormat;
    QTime cutoff;
    const auto zone =
        boundary.isValid() ? boundary.timeZone() : QTimeZone::systemTimeZone();
    visitArchiveRows(bytes, [&](QString line, ArchiveSpan span) {
        auto parsed = parseLine(entry, line);
        const auto format = readClock(parsed, query.timestampFormat);
        if (boundary.isValid() && entry.date == boundary.date())
        {
            if (!parsed.time.isValid())
            {
                page.skippedUntimedLines = true;
                return;
            }
            // Compare in the timestamp format actually used by this row.
            if (format != cutoffFormat)
            {
                cutoffFormat = format;
                cutoff = parseClock(boundary.toString(format), format).time;
            }
            if (!cutoff.isValid() || parsed.time > cutoff ||
                (!includeBoundary && parsed.time == cutoff))
            {
                return;
            }
        }
        page.lines.append(std::move(line));
        page.timestamps.append(QDateTime(entry.date, parsed.time, zone));
        page.spans.append(span);
    });
}

// A bounded forward read that always advances over oversized physical rows
// and only returns complete lines. The final unfinished row stays on disk.
LogTailPage readLogHeadPage(const QString &path, qint64 start)
{
    constexpr qint64 MAX_PAGE_BYTES = 64 * 1024;
    constexpr int MAX_PAGE_LINES = 200;
    LogTailPage page;
    const QFileInfo info(path);
    QFile file(path);
    if (info.isSymLink() || !info.isFile() || !file.open(QIODevice::ReadOnly))
    {
        page.error = QStringLiteral("This daily log is no longer available.");
        return page;
    }
    const auto size = file.size();
    if (start < 0 || start > size)
    {
        page.error = QStringLiteral("The log changed. Refresh to reload it.");
        return page;
    }
    const bool startsOnNewLine =
        start == 0 || (file.seek(start - 1) && file.read(1) == "\n");
    if (!file.seek(start))
    {
        page.error = QStringLiteral("Could not open this part of the log.");
        return page;
    }
    const auto length = std::min(MAX_PAGE_BYTES, size - start);
    auto bytes = file.read(length);
    if (bytes.size() != length)
    {
        page.error = QStringLiteral("The log changed or could not be read.");
        return page;
    }
    const auto firstNewline = startsOnNewLine ? -1 : bytes.indexOf('\n');
    if (!startsOnNewLine && firstNewline < 0)
    {
        page.begin = page.end = start + length;
        page.skippedLongLine = true;
        return page;
    }
    const auto begin = firstNewline + 1;
    auto end = begin;
    for (int i = 0; i < MAX_PAGE_LINES; ++i)
    {
        const auto newline = bytes.indexOf('\n', end);
        if (newline < 0)
        {
            break;
        }
        end = newline + 1;
    }
    page.begin = start + begin;
    if (end == begin ||
        (length < MAX_PAGE_BYTES && bytes.indexOf('\n', end) < 0))
    {
        // Treat end-of-file as reached when only a partial tail remains.
        page.end = start + length;
    }
    else
    {
        page.end = start + end;
    }
    page.bytes = bytes.mid(begin, end - begin);
    return page;
}

constexpr int ARCHIVE_BLOCKS_PER_REQUEST = 8;

}  // namespace

ArchivePage readEarlierArchivePage(Query query, const QDateTime &oldestLive,
                                   std::optional<ArchiveCursor> cursor,
                                   bool includeBoundary)
{
    ArchivePage page;
    if (!isDirectory(query.directory) || query.channel.isEmpty() ||
        query.platform.isEmpty())
    {
        return page;
    }
    query.exactChannel = true;
    query.from = QDate(1970, 1, 1);
    query.through = cursor ? cursor->date : oldestLive.isValid()
                                             ? oldestLive.date()
                                             : QDate::currentDate();
    QElapsedTimer clock;
    clock.start();
    Result scan;
    const std::atomic_bool cancel{false};
    auto logs = findLogs(query, cancel, clock, scan);
    std::ranges::sort(logs, [](const LogFile &a, const LogFile &b) {
        return a.date != b.date ? a.date > b.date : a.path < b.path;
    });

    int blocks = 0;
    for (auto it = logs.begin(); it != logs.end(); ++it)
    {
        const auto &entry = *it;
        auto end = cursor && entry.date == cursor->date ? cursor->end : -1;
        const auto nextLog = std::next(it);
        while (end != 0)
        {
            if (++blocks > ARCHIVE_BLOCKS_PER_REQUEST)
            {
                page.earlier = ArchiveCursor{entry.date, end};
                return page;
            }
            const auto tail = readLogTailPage(entry.path, end);
            if (!tail.error.isEmpty())
            {
                page.error = tail.error;
                break;
            }
            appendArchiveRows(page, entry, tail, query, oldestLive,
                              includeBoundary);
            end = tail.begin;
            if (!page.lines.empty())
            {
                page.date = entry.date;
                if (end > 0)
                {
                    page.earlier = ArchiveCursor{entry.date, end};
                }
                else if (nextLog != logs.end())
                {
                    page.earlier = ArchiveCursor{nextLog->date, -1};
                }
                if (includeBoundary)
                {
                    page.later =
                        ArchiveCursor{entry.date, page.spans.back().end};
                }
                return page;
            }
        }
    }
    return page;
}

ArchivePage readLaterArchivePage(Query query, const QDateTime &oldestLive,
                                 ArchiveCursor cursor)
{
    ArchivePage page;
    if (!isDirectory(query.directory) || query.channel.isEmpty() ||
        query.platform.isEmpty())
    {
        return page;
    }
    query.exactChannel = true;
    query.from = cursor.date;
    query.through =
        oldestLive.isValid() ? oldestLive.date() : QDate::currentDate();
    QElapsedTimer clock;
    clock.start();
    Result scan;
    const std::atomic_bool cancel{false};
    auto logs = findLogs(query, cancel, clock, scan);
    std::ranges::sort(logs, [](const LogFile &a, const LogFile &b) {
        return a.date != b.date ? a.date < b.date : a.path < b.path;
    });

    int blocks = 0;
    for (auto it = logs.begin(); it != logs.end(); ++it)
    {
        const auto &entry = *it;
        auto start =
            entry.date == cursor.date ? std::max<qint64>(0, cursor.end) : 0;
        const auto nextLog = std::next(it);
        const auto size = QFileInfo(entry.path).size();
        if (start > size)
        {
            page.error = QStringLiteral(
                "The log changed. Reopen recorded chat to refresh.");
            page.later = ArchiveCursor{entry.date, start};
            return page;
        }
        while (start < size)
        {
            if (++blocks > ARCHIVE_BLOCKS_PER_REQUEST)
            {
                page.later = ArchiveCursor{entry.date, start};
                return page;
            }
            const auto head = readLogHeadPage(entry.path, start);
            if (!head.error.isEmpty())
            {
                page.error = head.error;
                page.later = ArchiveCursor{entry.date, start};
                return page;
            }
            appendArchiveRows(page, entry, head, query, oldestLive, false);
            if (head.end <= start)
            {
                break;
            }
            start = head.end;
            if (!page.lines.isEmpty())
            {
                page.date = entry.date;
                if (start < size)
                {
                    page.later = ArchiveCursor{entry.date, start};
                }
                else if (nextLog != logs.end())
                {
                    page.later = ArchiveCursor{nextLog->date, 0};
                }
                return page;
            }
        }
    }
    return page;
}

Result search(const Query &query, const std::atomic_bool &cancel,
              const Evaluator &evaluate)
{
    Result result;
    if (query.directory.isEmpty() || !isDirectory(query.directory))
    {
        result.directoryUnavailable = true;
        return result;
    }
    QElapsedTimer clock;
    clock.start();
    auto logs = findLogs(query, cancel, clock, result);
    std::ranges::sort(logs, [](const LogFile &left, const LogFile &right) {
        return left.date != right.date ? left.date > right.date
                                       : left.path < right.path;
    });
    qint64 available = TOTAL_BYTES_LIMIT;
    for (const auto &log : logs)
    {
        if (stop(cancel, clock, result))
        {
            break;
        }
        if (result.filesRead + result.unreadableFiles >= FILE_LIMIT ||
            available <= 0)
        {
            result.limited = true;
            break;
        }
        scanFile(log, query, available, cancel, clock, evaluate, result);
        if ((!evaluate && result.hits.size() >= HIT_LIMIT) ||
            (query.sampleLimit > 0 && result.samples >= query.sampleLimit))
        {
            break;
        }
    }
    return result;
}

}  // namespace chatterino::localhistory
