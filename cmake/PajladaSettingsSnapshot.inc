// Included in the staged PajladaSettings backup source.
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QString>
#include <QTemporaryDir>

#include <optional>

namespace pajlada::Settings::Backup {
namespace {

QString nativeName(const std::filesystem::path &path)
{
#ifdef _WIN32
    return QString::fromStdWString(path.native());
#else
    return QFile::decodeName(path.c_str());
#endif
}

std::filesystem::path nativePath(const QString &path)
{
#ifdef _WIN32
    return path.toStdWString();
#else
    return QFile::encodeName(path).constData();
#endif
}

void saveWithSnapshot(
    const std::filesystem::path &path, const std::filesystem::path &backupBase,
    const Options &options,
    const std::function<void(const std::filesystem::path &, std::error_code &)> &write,
    std::error_code &error)
{
    using namespace Qt::StringLiterals;
    const auto name = nativeName(path);
    QLockFile lock(name + u".lock"_s);
    if (!lock.tryLock(0)) {
        error = std::make_error_code(std::errc::resource_unavailable_try_again);
        return;
    }

    std::optional<QTemporaryDir> previous;
    std::filesystem::path snapshot;
    if (options.enabled && options.numSlots > 0) {
        const bool existed = std::filesystem::exists(path, error);
        if (error) {
            return;
        }
        if (existed) {
            // QTemporaryFile retains its native handle after close().
            // Stage in a private directory so Windows can commit the file.
            previous.emplace(name + u".snapshot-XXXXXX"_s);
            if (!previous->isValid()) {
                error = std::make_error_code(std::errc::io_error);
                return;
            }
            const auto snapshotName = previous->filePath(u"settings.json"_s);
            const auto staged = nativePath(snapshotName);
            options.snapshot(path, staged, error);
            if (error) {
                return;
            }
            if (QFileInfo(snapshotName).size() > 0) {
                snapshot = staged;
            }
        }
    }

    // QSaveFile commits the primary atomically while there is still a
    // recoverable prior copy. Failed writes leave existing backup slots alone.
    write(path, error);
    if (error || snapshot.empty()) {
        return;
    }

    auto slot = [&backupBase](int number) {
        auto result = backupBase;
        result += "-" + std::to_string(number);
        return result;
    };
    std::error_code rotationError;
    for (int number = options.numSlots; number > 1; --number) {
        const auto earlier = slot(number - 1);
        const bool exists = std::filesystem::exists(earlier, rotationError);
        if (rotationError) {
            break;
        }
        if (exists) {
            detail::renameFile(earlier, slot(number), rotationError);
            if (rotationError) {
                break;
            }
        }
    }
    if (!rotationError) {
        detail::renameFile(snapshot, slot(1), rotationError);
    }
    if (rotationError) {
        // Saving has already committed. Keep its result distinct from a
        // recovery-slot failure so callers never undo a committed change.
        qWarning("MuggyRino could not rotate settings backups after saving.");
    }
}

}  // namespace
