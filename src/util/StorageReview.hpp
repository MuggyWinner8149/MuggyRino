// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QDate>
#include <QFileInfo>
#include <QString>
#include <QStringView>

#include <vector>

namespace chatterino::storage {

struct ChannelLogs {
    QString label;
    QString key;
    QFileInfoList dailyLogs;
};

struct Overview {
    QFileInfoList cacheFiles;
    std::vector<ChannelLogs> channels;
    qint64 chatLogsBytes = 0;
};

bool isManagedCacheFile(QStringView name);
Overview inspect(const QString &cachePath, const QString &logPath);
QFileInfoList olderDailyLogs(const ChannelLogs &logs, int days, QDate today);
qint64 totalBytes(const QFileInfoList &files);
qsizetype removeUnchanged(const QFileInfoList &files);

}  // namespace chatterino::storage
