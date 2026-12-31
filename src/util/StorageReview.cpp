// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/StorageReview.hpp"

#include "common/QLogging.hpp"

#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QUuid>

#include <optional>

#ifdef Q_OS_WIN
#    include <windows.h>

#    include <cstring>
#else
#    include <fcntl.h>
#    include <stdio.h>
#    include <sys/stat.h>
#    include <unistd.h>
#    ifdef Q_OS_LINUX
#        include <linux/fs.h>
#        include <sys/syscall.h>
#    endif
#endif

namespace chatterino::storage {
namespace {

constexpr auto FILES = QDir::Files | QDir::NoSymLinks | QDir::Hidden;

QString providerLabel(const QString &folder)
{
    if (folder == u"Youtube" || folder == u"YouTube")
    {
        return QStringLiteral("YouTube");
    }
    if (folder == u"Tiktok" || folder == u"TikTok")
    {
        return QStringLiteral("TikTok");
    }
    if (folder == u"Twitch" || folder == u"Kick" || folder == u"Irc")
    {
        return folder;
    }
    return {};
}

bool isLocalFile(const QFileInfo &info, const QString &canonicalDirectory)
{
    return !canonicalDirectory.isEmpty() && !info.isSymLink() &&
           info.isFile() &&
           info.canonicalFilePath() ==
               QDir(canonicalDirectory).filePath(info.fileName());
}

#ifdef Q_OS_WIN

class NativeFile
{
public:
    NativeFile(const QString &path, DWORD access, DWORD share)
        : handle(CreateFileW(reinterpret_cast<const wchar_t *>(path.utf16()),
                             access, share, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT, nullptr))
    {
    }
    NativeFile(const NativeFile &) = delete;
    NativeFile &operator=(const NativeFile &) = delete;
    ~NativeFile()
    {
        if (this->handle != INVALID_HANDLE_VALUE)
        {
            CloseHandle(this->handle);
        }
    }

    const HANDLE handle;
};

std::optional<FileStamp> fileStamp(HANDLE handle)
{
    FILE_ID_INFO id{};
    FILE_BASIC_INFO basic{};
    FILE_STANDARD_INFO standard{};
    if (handle == INVALID_HANDLE_VALUE ||
        !GetFileInformationByHandleEx(handle, FileIdInfo, &id, sizeof(id)) ||
        !GetFileInformationByHandleEx(handle, FileBasicInfo, &basic,
                                      sizeof(basic)) ||
        !GetFileInformationByHandleEx(handle, FileStandardInfo, &standard,
                                      sizeof(standard)) ||
        (basic.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        standard.Directory || standard.DeletePending ||
        standard.NumberOfLinks != 1)
    {
        return {};
    }

    FileStamp stamp{
        .volume = id.VolumeSerialNumber,
        .size = standard.EndOfFile.QuadPart,
        .modified = {basic.LastWriteTime.QuadPart, 0},
        .changed = {basic.ChangeTime.QuadPart, 0},
    };
    static_assert(sizeof(stamp.fileId) == sizeof(id.FileId.Identifier));
    std::memcpy(stamp.fileId.data(), id.FileId.Identifier,
                sizeof(stamp.fileId));
    return stamp;
}

std::optional<FileStamp> captureStamp(const QString &path)
{
    const NativeFile file(
        QDir::toNativeSeparators(path), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    return fileStamp(file.handle);
}

void removeReviewed(const ReviewedFile &original, CleanupResult &result)
{
    // Keep other writes and renames out between the identity check and
    // deletion. Windows deletes through the handle we just checked.
    const NativeFile file(
        QDir::toNativeSeparators(original.file.absoluteFilePath()),
        FILE_READ_ATTRIBUTES | DELETE, FILE_SHARE_READ);
    if (fileStamp(file.handle) == original.stamp)
    {
        FILE_DISPOSITION_INFO disposition{TRUE};
        if (SetFileInformationByHandle(file.handle, FileDispositionInfo,
                                       &disposition, sizeof(disposition)))
        {
            ++result.removed;
        }
    }
}

#else

class FileDescriptor
{
public:
    explicit FileDescriptor(int fd)
        : value(fd)
    {
    }
    FileDescriptor(const FileDescriptor &) = delete;
    FileDescriptor &operator=(const FileDescriptor &) = delete;
    ~FileDescriptor()
    {
        if (this->value >= 0)
        {
            close(this->value);
        }
    }

    const int value;
};

std::optional<FileStamp> fileStamp(const struct stat &metadata)
{
    if (!S_ISREG(metadata.st_mode) || metadata.st_nlink != 1)
    {
        return {};
    }
#    ifdef Q_OS_MACOS
    const auto modified = metadata.st_mtimespec;
    const auto changed = metadata.st_ctimespec;
#    else
    const auto modified = metadata.st_mtim;
    const auto changed = metadata.st_ctim;
#    endif
    return FileStamp{
        .volume = static_cast<quint64>(metadata.st_dev),
        .fileId = {static_cast<quint64>(metadata.st_ino), 0},
        .size = metadata.st_size,
        .modified = {modified.tv_sec, modified.tv_nsec},
        .changed = {changed.tv_sec, changed.tv_nsec},
    };
}

std::optional<FileStamp> fileStamp(int fd)
{
    struct stat metadata{};
    return fd >= 0 && fstat(fd, &metadata) == 0 ? fileStamp(metadata)
                                                : std::nullopt;
}

constexpr auto INSPECT_FLAGS = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
constexpr auto DIR_FLAGS = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY;

std::optional<FileStamp> captureStamp(const QString &path)
{
    const FileDescriptor file(
        open(QFile::encodeName(path).constData(), INSPECT_FLAGS));
    return fileStamp(file.value);
}

bool renameExclusive(int fromDir, int toDir, const char *name)
{
#    ifdef Q_OS_MACOS
    return renameatx_np(fromDir, name, toDir, name, RENAME_EXCL) == 0;
#    elif defined(Q_OS_LINUX) && defined(SYS_renameat2)
    return syscall(SYS_renameat2, fromDir, name, toDir, name,
                   RENAME_NOREPLACE) == 0;
#    else
    Q_UNUSED(fromDir);
    Q_UNUSED(toDir);
    Q_UNUSED(name);
    return false;
#    endif
}

void removeReviewed(const ReviewedFile &original, CleanupResult &result)
{
    const QFileInfo canonical(original.canonicalPath);
    const auto absoluteParent = canonical.absolutePath();
    const auto name = QFile::encodeName(canonical.fileName());
    const FileDescriptor parent(
        open(QFile::encodeName(absoluteParent).constData(), DIR_FLAGS));
    if (parent.value < 0)
    {
        return;
    }
    const FileDescriptor reviewed(
        openat(parent.value, name.constData(), INSPECT_FLAGS));
    if (fileStamp(reviewed.value) != original.stamp)
    {
        return;
    }

    // Claim the entry by an atomic move. Deletion happens in a private
    // directory only after confirming which object the move picked up.
    const auto stageName =
        QStringLiteral(".muggyrino-cleanup-%1")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto stage = QFile::encodeName(stageName);
    if (mkdirat(parent.value, stage.constData(), 0700) != 0)
    {
        return;
    }
    const FileDescriptor staging(
        openat(parent.value, stage.constData(), DIR_FLAGS));
    if (staging.value < 0 ||
        !renameExclusive(parent.value, staging.value, name.constData()))
    {
        unlinkat(parent.value, stage.constData(), AT_REMOVEDIR);
        return;
    }

    struct stat moved{};
    auto movedStamp = fstatat(staging.value, name.constData(), &moved,
                              AT_SYMLINK_NOFOLLOW) == 0
                          ? fileStamp(moved)
                          : std::nullopt;
    if (movedStamp)
    {
        // A rename changes ctime. The opened descriptor keeps its original
        // file ID in use until the move and comparison have both finished.
        movedStamp->changed = original.stamp.changed;
    }
    if (movedStamp == original.stamp &&
        unlinkat(staging.value, name.constData(), 0) == 0)
    {
        ++result.removed;
    }
    else if (!renameExclusive(staging.value, parent.value, name.constData()))
    {
        // Another file might already occupy the original name. Keep the
        // staged entry if restoring would overwrite it.
        result.retainedPaths.append(
            QDir(absoluteParent)
                .filePath(stageName + u'/' + canonical.fileName()));
        return;
    }
    unlinkat(parent.value, stage.constData(), AT_REMOVEDIR);
}

#endif

QDateTime lastModified(const FileStamp &stamp)
{
#ifdef Q_OS_WIN
    constexpr qint64 WINDOWS_EPOCH = 116444736000000000LL;
    return stamp.modified[0] > 0
               ? QDateTime::fromMSecsSinceEpoch(
                     (stamp.modified[0] - WINDOWS_EPOCH) / 10000)
               : QDateTime{};
#else
    return QDateTime::fromSecsSinceEpoch(stamp.modified[0])
        .addMSecs(stamp.modified[1] / 1000000);
#endif
}

std::optional<ReviewedFile> review(const QFileInfo &info)
{
    const auto canonical = info.canonicalFilePath();
    const auto size = info.size();
    const auto stamp = captureStamp(canonical);
    if (canonical.isEmpty() || !stamp || stamp->size != size)
    {
        return {};
    }
    return ReviewedFile{info, canonical, *stamp, lastModified(*stamp)};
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
    static const QRegularExpression known(QStringLiteral(
        R"(^(?:[0-9a-f]{64}|(?:global|[0-9]+)\.(?:betterttv|frankerfacez|seventv)|(?:ffzap-badges|potat-command-catalog)(?:\.meta)?\.json|(?:moltorino-supporter-badges|bluzyrino-badges|twitch-name-history)\.json)$)"));
    return known.match(name.toString()).hasMatch();
}

ReviewedFiles reviewCache(const QDir &dir, bool managedOnly)
{
    ReviewedFiles result;
    if (QFileInfo(dir.absolutePath()).isSymLink())
    {
        return result;
    }
    const auto canonical = dir.canonicalPath();
    for (const auto &file : dir.entryInfoList(QDir::Files | QDir::NoSymLinks))
    {
        if ((!managedOnly || isManagedCacheFile(file.fileName())) &&
            isLocalFile(file, canonical))
        {
            if (auto snapshot = review(file))
            {
                result.append(std::move(*snapshot));
            }
        }
    }
    return result;
}

Overview inspect(const QString &cachePath, const QString &logPath)
{
    Overview result;
    if (!cachePath.isEmpty())
    {
        result.cacheFiles = reviewCache(QDir(cachePath), true);
    }

    const QFileInfo logRoot(logPath);
    const auto canonicalLogRoot = logRoot.canonicalFilePath();
    if (logPath.isEmpty() || logRoot.isSymLink() || !logRoot.isDir() ||
        canonicalLogRoot.isEmpty())
    {
        return result;
    }

    QMap<QString, ChannelLogs> channels;
    QDirIterator iterator(logPath, {"*.log"}, FILES,
                          QDirIterator::Subdirectories);
    const QDir logs(logPath);
    while (iterator.hasNext())
    {
        iterator.next();
        const auto file = iterator.fileInfo();
        const auto relative = logs.relativeFilePath(file.absoluteFilePath());
        if (file.isSymLink() || file.canonicalFilePath() !=
                                    QDir(canonicalLogRoot).filePath(relative))
        {
            continue;
        }
        result.chatLogsBytes += file.size();

        const auto parts = relative.split(u'/');
        if (parts.size() != 4 || parts[1] != u"Channels" ||
            !logDate(parts[3], parts[2]).isValid())
        {
            continue;
        }
        const auto provider = providerLabel(parts[0]);
        if (provider.isEmpty())
        {
            continue;
        }
        if (auto snapshot = review(file))
        {
            const auto key = provider + u'/' + parts[2];
            auto &room = channels[key];
            room.key = key;
            room.label = provider + QStringLiteral(" · ") + parts[2];
            room.dailyLogs.append(std::move(*snapshot));
        }
    }
    for (auto &channel : channels)
    {
        result.channels.push_back(std::move(channel));
    }
    return result;
}

ReviewedFiles olderDailyLogs(const ChannelLogs &logs, int days, QDate today)
{
    ReviewedFiles result;
    if (days <= 0)
    {
        return result;
    }
    const auto cutoff = today.addDays(1 - days);
    for (const auto &reviewed : logs.dailyLogs)
    {
        const auto &file = reviewed.file;
        const auto date = logDate(file.fileName(), file.dir().dirName());
        const auto lastChanged = reviewed.modifiedAt.date();
        if (date.isValid() && date < cutoff && lastChanged.isValid() &&
            lastChanged < cutoff)
        {
            result.append(reviewed);
        }
    }
    return result;
}

qint64 totalBytes(const ReviewedFiles &files)
{
    qint64 bytes = 0;
    for (const auto &file : files)
    {
        bytes += file.stamp.size;
    }
    return bytes;
}

CleanupResult removeUnchanged(const ReviewedFiles &files)
{
    CleanupResult result;
    for (const auto &original : files)
    {
        const QFileInfo current(original.file.absoluteFilePath());
        if (!current.isSymLink() && current.isFile() &&
            current.canonicalFilePath() == original.canonicalPath)
        {
            removeReviewed(original, result);
        }
    }
    if (!result.retainedPaths.isEmpty())
    {
        qCWarning(chatterinoCache)
            << "Kept files that changed during cleanup at"
            << result.retainedPaths;
    }
    return result;
}

}  // namespace chatterino::storage
