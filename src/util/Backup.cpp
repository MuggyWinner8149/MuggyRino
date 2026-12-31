// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/Backup.hpp"

#include "common/QLogging.hpp"
#include "util/Expected.hpp"
#include "util/FilesystemHelpers.hpp"
#include "widgets/dialogs/RestoreBackupsDialog.hpp"

#include <pajlada/settings/settingmanager.hpp>
#include <rapidjson/document.h>
#include <rapidjson/prettywriter.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QRegularExpression>

#include <algorithm>

namespace {

constexpr auto CREDENTIALS = "accountCredentials";

QRegularExpression regexForFile(const QString &file)
{
    return QRegularExpression(
        QStringView(u"^%1\\.bkp-\\d+$").arg(QRegularExpression::escape(file)));
}

bool anyBackupsOf(const QString &directory, const QString &filename)
{
    QDir fileDir(directory);
    if (!fileDir.exists())
    {
        return false;
    }

    auto regex = regexForFile(filename);
    return std::ranges::any_of(fileDir.entryList(QDir::Files),
                               [&](const auto &entry) {
                                   return regex.match(entry).hasMatch();
                               });
}

chatterino::ExpectedStr<QByteArray> readSettingsFile(const QString &path)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
    {
        auto contents = file.readAll();
        if (file.error() == QFileDevice::NoError && file.atEnd())
        {
            return contents;
        }
    }
    return chatterino::makeUnexpected(file.errorString());
}

chatterino::ExpectedStr<void> saveSettingsFile(const QString &path,
                                              const QByteArray &contents)
{
    if (QFileInfo(path).isSymLink())
    {
        return chatterino::makeUnexpected(
            QStringLiteral("The settings destination is a symbolic link."));
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(contents) != contents.size() || !file.commit())
    {
        return chatterino::makeUnexpected(file.errorString());
    }
    return {};
}

}

namespace chatterino::backup {

ExpectedStr<QByteArray> settingsSnapshot(const QByteArray &settings,
                                         const QByteArray &currentProfile)
{
    rapidjson::Document document;
    document.Parse(settings.constData(), static_cast<size_t>(settings.size()));
    if (document.HasParseError() || !document.IsObject() || settings.contains('\0'))
    {
        return makeUnexpected(
            QStringLiteral("The settings could not be read for a backup."));
    }

    bool changed = false;
    while (document.RemoveMember(CREDENTIALS))
    {
        changed = true;
    }

    if (!currentProfile.isEmpty())
    {
        rapidjson::Document current;
        current.Parse(currentProfile.constData(),
                      static_cast<size_t>(currentProfile.size()));
        if (!current.HasParseError() && current.IsObject() && !currentProfile.contains('\0'))
        {
            const auto previous = current.FindMember(CREDENTIALS);
            if (previous != current.MemberEnd() && previous->value.IsObject())
            {
                auto &allocator = document.GetAllocator();
                rapidjson::Value value(previous->value, allocator);
                document.AddMember(rapidjson::StringRef(CREDENTIALS), value,
                                   allocator);
                changed = true;
            }
        }
    }

    if (!changed)
    {
        return settings;
    }

    rapidjson::StringBuffer buffer;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
    if (!document.Accept(writer))
    {
        return makeUnexpected(QStringLiteral("The settings snapshot is invalid."));
    }
    return QByteArray(buffer.GetString(), static_cast<qsizetype>(buffer.GetSize()));
}

void writeSettingsSnapshot(const std::filesystem::path &source,
                           const std::filesystem::path &destination,
                           std::error_code &error)
{
    const auto contents = readSettingsFile(stdPathToQString(source));
    if (!contents)
    {
        error = std::make_error_code(std::errc::io_error);
        return;
    }
    const auto snapshot = settingsSnapshot(*contents);
    if (!snapshot)
    {
        // A damaged JSON document cannot be redacted reliably.
        qCWarning(chatterinoSettings) << "Skipped a damaged settings snapshot";
        return;
    }
    if (!saveSettingsFile(stdPathToQString(destination), *snapshot))
    {
        error = std::make_error_code(std::errc::io_error);
    }
}

ExpectedStr<void> restoreSettingsBackup(const BackupFile &backup)
{
    const auto input = readSettingsFile(stdPathToQString(backup.path));
    if (!input)
    {
        return makeUnexpected(input.error());
    }
    const auto destination = stdPathToQString(backup.dstPath);
    QByteArray current;
    if (QFileInfo::exists(destination))
    {
        const auto file = readSettingsFile(destination);
        if (!file)
        {
            return makeUnexpected(file.error());
        }
        current = *file;
    }
    const auto snapshot = settingsSnapshot(*input, current);
    if (!snapshot)
    {
        return makeUnexpected(snapshot.error());
    }
    return saveSettingsFile(destination, *snapshot);
}

bool filterClearedCredentials(const std::filesystem::path &path,
                              std::string_view serialized, std::string &filtered)
{
    if (serialized.find("\"accountCredentials\"") == std::string_view::npos)
    {
        return true;
    }

    const auto current = readSettingsFile(stdPathToQString(path));
    if (!current)
    {
        // Avoid guessing which secrets to preserve if the primary is
        // still present but unreadable.
        return !QFileInfo::exists(stdPathToQString(path));
    }
    rapidjson::Document onDisk;
    onDisk.Parse(current->constData(), static_cast<size_t>(current->size()));
    if (onDisk.HasParseError() || !onDisk.IsObject())
    {
        return true;  // The in-memory settings are the recovery source.
    }
    rapidjson::Document outgoing;
    outgoing.Parse(serialized.data(), serialized.size());
    if (outgoing.HasParseError() || !outgoing.IsObject())
    {
        return false;
    }
    const auto candidates = outgoing.FindMember(CREDENTIALS);
    if (candidates == outgoing.MemberEnd() || !candidates->value.IsObject())
    {
        return true;
    }

    // An older running instance may still have the legacy entry in memory.
    // Keep only the exact values that remain in the primary on disk.
    const auto previous = onDisk.FindMember(CREDENTIALS);
    auto &entries = candidates->value;
    bool changed = false;
    for (auto entry = entries.MemberBegin(); entry != entries.MemberEnd();)
    {
        bool unchanged = false;
        if (previous != onDisk.MemberEnd() && previous->value.IsObject())
        {
            const auto old = previous->value.FindMember(entry->name);
            unchanged = old != previous->value.MemberEnd() &&
                        entry->value == old->value;
        }
        if (unchanged)
        {
            ++entry;
        }
        else
        {
            entry = entries.RemoveMember(entry);
            changed = true;
        }
    }
    if (!changed)
    {
        return true;
    }
    if (entries.MemberCount() == 0)
    {
        outgoing.RemoveMember(CREDENTIALS);
    }
    rapidjson::StringBuffer buffer;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
    if (!outgoing.Accept(writer))
    {
        return false;
    }
    filtered.assign(buffer.GetString(), buffer.GetSize());
    return true;
}

std::vector<BackupFile> findBackupsFor(const QString &directory,
                                       const QString &filename)
{
    QDir fileDir(directory);
    if (!fileDir.exists())
    {
        return {};
    }
    auto dst = qStringToStdPath(fileDir.filePath(filename));

    auto regex = regexForFile(filename);
    std::vector<BackupFile> backups;
    const auto entries = fileDir.entryInfoList(QDir::Files, QDir::Time);
    auto testSM = pajlada::Settings::SettingManager();
    testSM.saveMethod =
        pajlada::Settings::SettingManager::SaveMethod::SaveManually;

    for (const auto &entry : entries)
    {
        if (!regex.match(entry.fileName()).hasMatch())
        {
            continue;
        }
        auto canonicalPath = entry.filesystemCanonicalFilePath();

        BackupState state = BackupState::UnableToRead;
        using LoadError = pajlada::Settings::SettingManager::LoadError;

        auto res = testSM.loadFrom(canonicalPath);
        switch (res)
        {
            case LoadError::NoError:
                state = BackupState::Ok;
                break;

            case LoadError::CannotOpenFile:
            case LoadError::FileHandleError:
            case LoadError::FileReadError:
            case LoadError::FileSeekError:
                state = BackupState::UnableToRead;
                break;

            case LoadError::JSONParseError:
                state = BackupState::BadContents;
                break;

            case LoadError::SavingFromTemporaryFileFailed:

                assert(false);
                break;
        }

        backups.emplace_back(BackupFile{
            .path = canonicalPath,
            .dstPath = dst,
            .lastModified = entry.lastModified(),
            .fileSize = entry.size(),
            .state = state,
        });
    }

    return backups;
}

void loadWithBackups(const FileData &fileData,
                     const std::function<ExpectedStr<void>()> &load)
{
    while (true)
    {
        auto loadResult = load();
        if (loadResult)
        {
            return;
        }
        qCDebug(chatterinoSettings)
            << fileData.fileKind << "failed to load:" << loadResult.error();

        if (!anyBackupsOf(fileData.directory, fileData.fileName))
        {
            qCDebug(chatterinoSettings)
                << "No backups for" << fileData.fileKind;
            return;
        }

        RestoreBackupsDialog dialog(fileData, loadResult.error());
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        auto ret = dialog.exec();
        if (ret != QDialog::Accepted)
        {
            return;
        }

        qCDebug(chatterinoSettings) << "Retrying to load" << fileData.fileKind;
    }
}

void loadSettingManagerWithBackups(
    const FileData &fileData,
    const std::shared_ptr<pajlada::Settings::SettingManager> &manager)
{
    loadWithBackups(fileData, [manager]() -> ExpectedStr<void> {
        using LoadError = pajlada::Settings::SettingManager::LoadError;
        switch (manager->load())
        {
            case LoadError::NoError:
                return {};
            case LoadError::CannotOpenFile:
                return makeUnexpected("Failed to open file");
            case LoadError::FileHandleError:
                return makeUnexpected("File handle error");
            case LoadError::FileReadError:
                return makeUnexpected("Failed to read file");
            case LoadError::FileSeekError:
                return makeUnexpected("Failed to seek in file");
            case LoadError::JSONParseError:
                return makeUnexpected("File contained malformed JSON");
            case LoadError::SavingFromTemporaryFileFailed:
                return makeUnexpected("Failed to load temporary file");
        }
        return makeUnexpected("Unknown error");
    });
}

}
