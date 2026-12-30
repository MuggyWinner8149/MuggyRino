// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/StorageReview.hpp"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>

#include <filesystem>
#include <utility>

namespace chatterino::storage {
namespace {

constexpr auto FILES = QDir::Files | QDir::NoSymLinks | QDir::Hidden;
const QStringList PROVIDERS{"Twitch", "Kick", "YouTube", "TikTok", "Irc"};

bool isLocalFile(const QFileInfo &info, const QString &canonicalDirectory)
{
    return !canonicalDirectory.isEmpty() && !info.isSymLink() && info.isFile() &&
           info.canonicalFilePath() ==
               QDir(canonicalDirectory).filePath(info.fileName());
}

bool isUnshared(const QString &name)
{
#ifdef Q_OS_WIN
    const std::filesystem::path path(name.toStdWString());
#else
    const std::filesystem::path path(QFile::encodeName(name).constData());
#endif
    std::error_code error;
    return std::filesystem::hard_link_count(path, error) == 1 && !error;
}

QDate logDate(const QString &name, const QString &channel)
{
    if (!name.startsWith(channel + u'-') || !name.endsWith(u".log") ||
        name.size() != channel.size() + 15)
    {
        return {};
    }
    return QDate::fromString(name.mid(channel.size() + 1, 10), Qt::ISODate);
}

}  // namespace

bool isManagedCacheFile(QStringView name)
{
    static const QRegularExpression known(
        QStringLiteral(R"(^(?:[0-9a-f]{64}|(?:global|[0-9]+)\.(?:betterttv|frankerfacez|seventv)|(?:ffzap-badges|potat-command-catalog)(?:\.meta)?\.json|(?:moltorino-supporter-badges|bluzyrino-badges|twitch-name-history)\.json)$)"));
    return known.match(name.toString()).hasMatch();
}

Overview inspect(const QString &cachePath, const QString &logPath)
{
    Overview result;
    if (!cachePath.isEmpty() && !QFileInfo(cachePath).isSymLink())
    {
        const QDir cache(cachePath);
        const auto canonical = cache.canonicalPath();
        for (const auto &file : cache.entryInfoList(FILES))
        {
            if (isManagedCacheFile(file.fileName()) &&
                isLocalFile(file, canonical) && isUnshared(file.absoluteFilePath()))
            {
                // Capture metadata now for the later confirmation step.
                file.size();
                file.lastModified();
                result.cacheFiles.append(file);
            }
        }
    }

    const QFileInfo logRoot(logPath);
    const auto canonicalLogRoot = logRoot.canonicalFilePath();
    if (logPath.isEmpty() || logRoot.isSymLink() || !logRoot.isDir() ||
        canonicalLogRoot.isEmpty())
    {
        return result;
    }

    QMap<QString, ChannelLogs> channels;
    QDirIterator iterator(logPath, {"*.log"}, FILES, QDirIterator::Subdirectories);
    const QDir logs(logPath);
    while (iterator.hasNext())
    {
        iterator.next();
        const auto file = iterator.fileInfo();
        const auto relative = logs.relativeFilePath(file.absoluteFilePath());
        if (file.isSymLink() ||
            file.canonicalFilePath() != QDir(canonicalLogRoot).filePath(relative))
        {
            continue;
        }
        result.chatLogsBytes += file.size();

        const auto parts = relative.split(u'/');
        if (parts.size() != 4 || !PROVIDERS.contains(parts[0]) ||
            parts[1] != u"Channels" || !logDate(parts[3], parts[2]).isValid() ||
            !isUnshared(file.absoluteFilePath()))
        {
            continue;
        }
        const auto key = parts[0] + u'/' + parts[2];
        auto &room = channels[key];
        room.key = key;
        room.label = parts[0] + QStringLiteral(" · ") + parts[2];
        file.lastModified();
        room.dailyLogs.append(file);
    }
    for (auto &channel : channels)
    {
        result.channels.push_back(std::move(channel));
    }
    return result;
}

QFileInfoList olderDailyLogs(const ChannelLogs &logs, int days, QDate today)
{
    QFileInfoList result;
    if (days <= 0)
    {
        return result;
    }
    const auto cutoff = today.addDays(1 - days);
    for (const auto &file : logs.dailyLogs)
    {
        const auto date = logDate(file.fileName(), file.dir().dirName());
        const auto lastChanged = file.lastModified().date();
        if (date.isValid() && date < cutoff && lastChanged.isValid() &&
            lastChanged < cutoff)
        {
            result.append(file);
        }
    }
    return result;
}

qint64 totalBytes(const QFileInfoList &files)
{
    qint64 bytes = 0;
    for (const auto &file : files)
    {
        bytes += file.size();
    }
    return bytes;
}

qsizetype removeUnchanged(const QFileInfoList &files)
{
    qsizetype removed = 0;
    for (const auto &original : files)
    {
        const QFileInfo current(original.absoluteFilePath());
        if (!current.isSymLink() && current.isFile() &&
            !current.canonicalFilePath().isEmpty() &&
            current.canonicalFilePath() == original.canonicalFilePath() &&
            current.size() == original.size() &&
            current.lastModified() == original.lastModified() &&
            isUnshared(current.absoluteFilePath()) &&
            QFile::remove(current.absoluteFilePath()))
        {
            ++removed;
        }
    }
    return removed;
}

}  // namespace chatterino::storage
