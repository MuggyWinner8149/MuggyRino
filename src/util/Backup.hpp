// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class QJsonValue;

namespace chatterino {
class Paths;
}

namespace pajlada::Settings {
class SettingManager;
}

namespace chatterino::backup {

enum class BackupState : uint8_t {

    Ok,

    UnableToRead,

    BadContents,
};

struct BackupFile {
    std::filesystem::path path;
    std::filesystem::path dstPath;
    QDateTime lastModified;
    qint64 fileSize = 0;
    BackupState state = BackupState::Ok;
};

// Portable snapshots do not contain the old provider secret namespace.
// A restore may preserve still-unmigrated credentials from the current profile.
ExpectedStr<QByteArray> settingsSnapshot(
    const QByteArray &settings, const QByteArray &currentProfile = {});

void writeSettingsSnapshot(const std::filesystem::path &source,
                           const std::filesystem::path &destination,
                           std::error_code &error);
ExpectedStr<void> restoreSettingsBackup(const BackupFile &backup);
bool filterClearedCredentials(const std::filesystem::path &path,
                              std::string_view serialized, std::string &filtered);

struct FileData {

    QString fileName;
    QString directory;

    QString fileKind;

    QString fileDescription;
};

std::vector<BackupFile> findBackupsFor(const QString &directory,
                                       const QString &filename);

void loadWithBackups(const FileData &fileData,
                     const std::function<ExpectedStr<void>()> &load);

void loadSettingManagerWithBackups(
    const FileData &fileData,
    const std::shared_ptr<pajlada::Settings::SettingManager> &manager);

}

Q_DECLARE_METATYPE(chatterino::backup::BackupFile);
