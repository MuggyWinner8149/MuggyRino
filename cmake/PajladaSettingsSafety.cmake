# MuggyRino's pinned settings library does not check completion of disk writes.
# Patch an isolated build copy so configuring never changes the submodule.

function(muggy_settings_replace file before after)
    file(READ "${file}" contents)
    string(FIND "${contents}" "${before}" offset)
    if(offset EQUAL -1)
        message(FATAL_ERROR "The pinned PajladaSettings source changed. Review the save hardening in ${file}.")
    endif()
    string(REPLACE "${before}" "${after}" patched "${contents}")
    file(WRITE "${file}" "${patched}")
endfunction()

function(muggy_stage_settings_library output)
    set(upstream "${CMAKE_SOURCE_DIR}/lib/settings")
    set(patched "${CMAKE_BINARY_DIR}/muggyrino-pajlada-settings")
    # The parent already declares RapidJSON, PajladaSignals, and
    # PajladaSerialize, so this copy does not need their nested checkouts.
    file(COPY "${upstream}/" DESTINATION "${patched}"
        PATTERN ".git" EXCLUDE PATTERN "external" EXCLUDE)
    foreach(source IN ITEMS
        src/settings/settingmanager.cpp src/settings/backup.cpp
        include/pajlada/settings/backup.hpp include/pajlada/settings/settingmanager.hpp)
        configure_file("${upstream}/${source}" "${patched}/${source}" COPYONLY)
    endforeach()

    set(manager "${patched}/src/settings/settingmanager.cpp")
    muggy_settings_replace("${manager}" [[#include <fstream>]] [[#include <fstream>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QString>]])
    muggy_settings_replace("${manager}" [[                ec = std::make_error_code(std::errc::io_error);
            } else {
                this->hasUnsavedChanges = false;
            }]] [[                ec = std::make_error_code(std::errc::io_error);
            }]])
    muggy_settings_replace("${manager}" [[    return ptr.Erase(this->document);
}

void
SettingManager::clearSettings]] [[    const bool erased = ptr.Erase(this->document);
    if (erased) {
        this->hasUnsavedChanges = true;
    }
    return erased;
}

void
SettingManager::clearSettings]])
    muggy_settings_replace("${manager}" [[    return SaveResult::Success;
}

bool
SettingManager::writeTo]] [[    this->hasUnsavedChanges = false;
    return SaveResult::Success;
}

bool
SettingManager::writeTo]])
    muggy_settings_replace("${manager}" [[    std::ofstream fh(path, std::ios::binary | std::ios::out);
    if (!fh) {
        // Unable to open file at `path`
        return false;
    }

    rapidjson::StringBuffer buffer;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
    this->document.Accept(writer);

    fh.write(buffer.GetString(), buffer.GetSize());

    return true;]] [[#ifdef _WIN32
    const auto name = QString::fromStdWString(path.native());
#else
    const auto name = QFile::decodeName(path.c_str());
#endif
    if (QFileInfo(name).isSymLink()) {
        return false;
    }

    rapidjson::StringBuffer buffer;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
    if (!this->document.Accept(writer)) {
        return false;
    }

    QSaveFile file(name);
    file.setDirectWriteFallback(false);
    std::string_view contents(buffer.GetString(), buffer.GetSize());
    std::string filtered;
    if (useFilter && this->backup.filter && !this->backup.filter(path, contents, filtered)) {
        return false;
    }
    if (!filtered.empty()) {
        contents = filtered;
    }
    const auto size = static_cast<qint64>(contents.size());
    return file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
           file.write(contents.data(), size) == size && file.commit();]])
    muggy_settings_replace("${manager}"
        [[SettingManager::writeTo(const std::filesystem::path &path)]]
        [[SettingManager::writeTo(const std::filesystem::path &path, bool useFilter)]])
    muggy_settings_replace("${manager}"
        [[if (!this->writeTo(tmpPath)) {]]
        [[if (!this->writeTo(tmpPath, true)) {]])

    set(backup_header "${patched}/include/pajlada/settings/backup.hpp")
    muggy_settings_replace("${backup_header}" [[#include <functional>]] [[#include <functional>
#include <string_view>]])
    muggy_settings_replace("${backup_header}" [[struct Options {]] [[using SnapshotWriter =
    std::function<void(const std::filesystem::path &source,
                       const std::filesystem::path &destination,
                       std::error_code &error)>;
using SaveFilter = std::function<bool(const std::filesystem::path &destination,
                                      std::string_view serialized,
                                      std::string &filtered)>;

struct Options {]])
    muggy_settings_replace("${backup_header}" [[    std::uint8_t numSlots = 3;]] [[    std::uint8_t numSlots = 3;
    /// An optional atomic snapshot writer. The primary stays in place.
    SnapshotWriter snapshot;
    SaveFilter filter;]])

    set(manager_header "${patched}/include/pajlada/settings/settingmanager.hpp")
    muggy_settings_replace("${manager_header}" [[    void setBackupSlots(uint8_t numSlots);]] [[    void setBackupSlots(uint8_t numSlots);

    void setBackupSnapshot(const Backup::SnapshotWriter &snapshot,
                           const Backup::SaveFilter &filter = {})
    {
        this->backup.snapshot = snapshot;
        this->backup.filter = filter;
    }]])
    muggy_settings_replace("${manager_header}"
        [[bool writeTo(const std::filesystem::path &path);]]
        [[bool writeTo(const std::filesystem::path &path, bool useFilter = false);]])

    set(backup_source "${patched}/src/settings/backup.cpp")
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PajladaSettingsSnapshot.inc" snapshot)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PajladaSettingsSnapshot.inc")
    muggy_settings_replace("${backup_source}" [[namespace pajlada::Settings::Backup {]]
        "${snapshot}")
    muggy_settings_replace("${backup_source}" [[    doWrite(tmpPath, ec);]] [[    if (options.snapshot) {
        saveWithSnapshot(realPath, bkpPath, options, doWrite, ec);
        return;
    }

    doWrite(tmpPath, ec);]])

    set(${output} "${patched}" PARENT_SCOPE)
endfunction()
