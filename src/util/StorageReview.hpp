// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <QStringView>

#include <array>
#include <vector>

namespace chatterino::storage {

struct FileStamp {
    quint64 volume = 0;
    std::array<quint64, 2> fileId{};
    qint64 size = 0;
    std::array<qint64, 2> modified{};
    std::array<qint64, 2> changed{};
    bool operator==(const FileStamp &) const = default;
};

struct ReviewedFile {
    QFileInfo file;
    QString canonicalPath;
    FileStamp stamp;
    QDateTime modifiedAt;
};

using ReviewedFiles = QList<ReviewedFile>;

struct ChannelLogs {
    QString label;
    QString key;
    ReviewedFiles dailyLogs;
};

struct Overview {
    ReviewedFiles cacheFiles;
    std::vector<ChannelLogs> channels;
    qint64 chatLogsBytes = 0;
};

struct CleanupResult {
    qsizetype removed = 0;
    QStringList retainedPaths;
};

bool isManagedCacheFile(QStringView name);
ReviewedFiles reviewCache(const QDir &dir, bool managedOnly);
Overview inspect(const QString &cachePath, const QString &logPath);
ReviewedFiles olderDailyLogs(const ChannelLogs &logs, int days, QDate today);
qint64 totalBytes(const ReviewedFiles &files);
CleanupResult removeUnchanged(const ReviewedFiles &files);

}  // namespace chatterino::storage
