// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "common/AccountCredentials.hpp"

#include "Application.hpp"
#include "common/ChatterinoSetting.hpp"
#include "common/QLogging.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/FilesystemHelpers.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QPointer>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>

#include <filesystem>
#include <tuple>

namespace chatterino {
namespace {

using namespace Qt::Literals::StringLiterals;
constexpr auto PLAINTEXT_ROOT = "/accountCredentials/";
const auto MISSING = u"Credential was not found."_s;
const auto SAVE_ERROR =
    u"Could not clear the old credential from settings. Check available disk space and try again."_s;
const auto READ_ONLY = u"Account changes are disabled in this window."_s;

std::string plaintextPath(const QString &key)
{
    return PLAINTEXT_ROOT + key.toUtf8()
                                .toBase64(QByteArray::Base64UrlEncoding |
                                          QByteArray::OmitTrailingEquals)
                                .toStdString();
}

ExpectedStr<QString> readProfileId(const QString &path)
{
    std::error_code error;
    const auto nativeStatus =
        std::filesystem::symlink_status(qStringToStdPath(path), error);
    if (nativeStatus.type() == std::filesystem::file_type::not_found &&
        (!error || error == std::errc::no_such_file_or_directory))
    {
        return QString{};
    }

    QFile file(path);
    if (error || !std::filesystem::is_regular_file(nativeStatus) ||
        !file.open(QIODevice::ReadOnly))
    {
        return makeUnexpected(
            u"Could not open the account credential profile."_s);
    }

    const auto bytes = file.read(37);
    const auto id = QString::fromLatin1(bytes);
    const QUuid uuid(id);
    if (file.error() != QFileDevice::NoError || !file.atEnd() ||
        uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != id)
    {
        return makeUnexpected(
            u"The account credential profile ID is invalid."_s);
    }
    return id;
}

ExpectedStr<QString> profileId(const QDir &directory, bool create)
{
    const auto path = directory.filePath(u"provider-store-id"_s);
    auto id = readProfileId(path);
    if (!id || !id->isEmpty() || !create)
    {
        return id;
    }

    QLockFile lock(path + u".lock"_s);
    if (!lock.tryLock(0))
    {
        return makeUnexpected(u"The credential profile is busy. Try again."_s);
    }
    id = readProfileId(path);
    if (!id || !id->isEmpty())
    {
        return id;
    }

    const auto value = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto bytes = value.toLatin1();
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(
            u"Could not save the account credential profile ID."_s);
    }
    return value;
}

QString legacyFingerprint(const QString &record)
{
    if (record.isEmpty())
    {
        return {};
    }
    return QString::fromLatin1(
        QCryptographicHash::hash(record.toUtf8(), QCryptographicHash::Sha256)
            .toHex());
}

struct Record {
    QString value;
    QString sourceFingerprint;
    bool replaced = false;
};

QString encodeRecord(const Record &record)
{
    return QString::fromUtf8(
        QJsonDocument(QJsonObject{{u"value"_s, record.value},
                                  {u"legacy"_s, record.sourceFingerprint},
                                  {u"replaced"_s, record.replaced}})
            .toJson(QJsonDocument::Compact));
}

ExpectedStr<Record> decodeRecord(const QString &record)
{
    const auto json = QJsonDocument::fromJson(record.toUtf8()).object();
    const auto value = json.value(u"value"_s);
    if (!value.isString())
    {
        return makeUnexpected(
            u"The saved account credential is invalid. Reconnect this account."_s);
    }
    return Record{value.toString(), json.value(u"legacy"_s).toString(),
                  json.value(u"replaced"_s).toBool()};
}

ExpectedStr<QString> availableCredential(const QString &value)
{
    if (value.isEmpty())
    {
        return makeUnexpected(MISSING);
    }
    return value;
}

}  // namespace

AccountCredentials::AccountCredentials(Backend backend)
    : backend_(std::move(backend))
{
    if (!this->backend_.save)
    {
        this->backend_.save = [] {
            return getSettings()->requestSave() ==
                   pajlada::Settings::SettingManager::SaveResult::Success;
        };
    }
    if (!this->backend_.canSave)
    {
        this->backend_.canSave = [] {
            return getSettings()->isSaveEnabled();
        };
    }
    if (!this->backend_.profileDirectory)
    {
        this->backend_.profileDirectory = [] {
            return getApp()->getPaths().miscDirectory;
        };
    }
    if (!this->backend_.read)
    {
        this->backend_.read = [](const QString &key, const QString &directory,
                                 ReadCallback callback) {
            SecureCredentials::read(key, std::move(callback), directory);
        };
    }
    if (!this->backend_.write)
    {
        this->backend_.write = [](const QString &key, const QString &directory,
                                  const QString &record,
                                  WriteCallback callback) {
            SecureCredentials::write(key, record, std::move(callback),
                                     directory);
        };
    }
    if (!this->backend_.remove)
    {
        this->backend_.remove = [](const QString &key, const QString &directory,
                                   WriteCallback callback) {
            SecureCredentials::remove(key, std::move(callback), directory);
        };
    }
}

ExpectedStr<AccountCredentials::Location> AccountCredentials::locate(
    const QString &key, bool writable, bool createProfile) const
{
    const auto directory =
        QFileInfo(this->backend_.profileDirectory()).canonicalFilePath();
    if (directory.isEmpty())
    {
        return makeUnexpected(u"The credential profile could not be opened."_s);
    }
    const auto id = profileId(QDir(directory), writable && createProfile);
    if (!id)
    {
        return makeUnexpected(id.error());
    }
    if (id->isEmpty())
    {
        return Location{};
    }

    Location location{u"provider-v2:%1:%2"_s.arg(*id, key), directory, {}};
    if (writable)
    {
        const auto keyName =
            QCryptographicHash::hash(location.key.toUtf8(),
                                     QCryptographicHash::Sha256)
                .toHex();
        const auto lockPath = QDir(directory).filePath(
            u".provider-%1.lock"_s.arg(QString::fromLatin1(keyName)));
        location.lock = std::make_shared<QLockFile>(lockPath);
        // The vault can prompt or wait for the desktop service. Consider a
        // lock stale only when its owning process is gone.
        location.lock->setStaleLockTime(0);
        if (!location.lock->tryLock(0))
        {
            return makeUnexpected(
                u"This account's credentials are busy. Try again."_s);
        }
    }
    return location;
}

void AccountCredentials::enqueue(const QString &key,
                                 std::function<void()> operation)
{
    auto &queue = this->pending_[key];
    queue.push_back(std::move(operation));
    if (queue.size() == 1)
    {
        QTimer::singleShot(0, this, [this, key] {
            auto operation = this->pending_[key].front();
            operation();
        });
    }
}

void AccountCredentials::finish(const QString &key,
                                std::function<void()> callback)
{
    auto &queue = this->pending_[key];
    queue.pop_front();
    if (queue.empty())
    {
        this->pending_.remove(key);
    }
    else
    {
        QTimer::singleShot(0, this, [this, key] {
            auto operation = this->pending_[key].front();
            operation();
        });
    }
    callback();
}

ExpectedStr<void> AccountCredentials::erasePlaintext(const QString &key)
{
    const auto path = plaintextPath(key);
    const auto original = QStringSetting::get(path);
    if (original.isEmpty())
    {
        return {};
    }

    pajlada::Settings::SettingManager::gRemoveSetting(path);
    if (!this->backend_.save())
    {
        QStringSetting::set(path, original);
        qCWarning(chatterinoSettings)
            << "Could not clear an old provider credential from settings";
        return makeUnexpected(SAVE_ERROR);
    }
    return {};
}

void AccountCredentials::writeVerified(const Location &location,
                                       const QString &record,
                                       WriteCallback callback)
{
    this->backend_.write(
        location.key, location.directory, record,
        [self = QPointer(this), location, record,
         callback = std::move(callback)](ExpectedStr<void> result) mutable {
            if (!self)
            {
                return;
            }
            if (!result)
            {
                callback(std::move(result));
                return;
            }

            self->backend_.read(
                location.key, location.directory,
                [self, location, record, callback = std::move(callback)](
                    ExpectedStr<QString> saved) mutable {
                    if (!self)
                    {
                        return;
                    }
                    if (!saved)
                    {
                        callback(makeUnexpected(saved.error()));
                    }
                    else if (*saved != record)
                    {
                        callback(makeUnexpected(
                            u"The system credential store did not confirm this save."_s));
                    }
                    else
                    {
                        callback({});
                    }
                });
        });
}

void AccountCredentials::read(const QString &key, ReadCallback callback)
{
    this->enqueue(key, [this, key, callback = std::move(callback)] {
        const auto writable = this->backend_.canSave();
        const auto previous = QStringSetting::get(plaintextPath(key));
        const auto location = this->locate(key, writable, !previous.isEmpty());
        const auto done = [self = QPointer(this), key, callback,
                           lock = location ? location->lock : nullptr](
                              ExpectedStr<QString> result) {
            if (lock)
            {
                lock->unlock();
            }
            if (self)
            {
                self->finish(key, [callback, result = std::move(result)] {
                    callback(result);
                });
            }
        };
        if (!location)
        {
            done(makeUnexpected(location.error()));
            return;
        }
        if (location->key.isEmpty())
        {
            if (previous.isEmpty())
            {
                done(makeUnexpected(MISSING));
            }
            else if (const auto old = decodeRecord(previous))
            {
                done(availableCredential(old->value));
            }
            else
            {
                done(makeUnexpected(old.error()));
            }
            return;
        }

        this->backend_.read(
            location->key, location->directory,
            [self = QPointer(this), key, writable, location = *location,
             previous, done](ExpectedStr<QString> saved) {
                if (!self)
                {
                    return;
                }
                if (!saved && saved.error() != MISSING)
                {
                    done(makeUnexpected(saved.error()));
                    return;
                }
                if (saved)
                {
                    const auto record = decodeRecord(*saved);
                    if (!record)
                    {
                        done(makeUnexpected(record.error()));
                        return;
                    }

                    const auto old = decodeRecord(previous);
                    const bool sameValue = old && !record->value.isEmpty() &&
                                           old->value == record->value;
                    const bool authorizedReplacement =
                        record->replaced && !previous.isEmpty() &&
                        record->sourceFingerprint ==
                            legacyFingerprint(previous);
                    if (writable && (sameValue || authorizedReplacement))
                    {
                        const auto cleared = self->erasePlaintext(key);
                        if (!cleared && record->value.isEmpty())
                        {
                            done(makeUnexpected(cleared.error()));
                            return;
                        }
                    }
                    else if (old && !record->value.isEmpty() &&
                             old->value != record->value && !record->replaced)
                    {
                        // Retry the migration below. A differing vault entry
                        // from a migration never authorizes erasing the source.
                        saved = makeUnexpected(MISSING);
                    }
                    if (saved)
                    {
                        done(availableCredential(record->value));
                        return;
                    }
                }

                if (previous.isEmpty())
                {
                    // Older builds used an OS-user-wide key. Its profile
                    // ownership cannot be inferred from the provider account.
                    done(makeUnexpected(MISSING));
                    return;
                }
                const auto old = decodeRecord(previous);
                if (!old)
                {
                    done(makeUnexpected(old.error()));
                    return;
                }
                if (!writable || old->value.isEmpty())
                {
                    done(availableCredential(old->value));
                    return;
                }
                const auto value = old->value;
                self->writeVerified(
                    location,
                    encodeRecord({value, legacyFingerprint(previous), false}),
                    [self, key, value, done](ExpectedStr<void> result) {
                        if (!self)
                        {
                            return;
                        }
                        if (!result)
                        {
                            done(makeUnexpected(result.error()));
                            return;
                        }
                        std::ignore = self->erasePlaintext(key);
                        done(availableCredential(value));
                    });
            });
    });
}

void AccountCredentials::write(const QString &key, const QString &value,
                               WriteCallback callback)
{
    this->change(key, value, std::move(callback));
}

void AccountCredentials::remove(const QString &key, WriteCallback callback)
{
    this->change(key, std::nullopt, std::move(callback));
}

void AccountCredentials::change(const QString &key,
                                std::optional<QString> value,
                                WriteCallback callback)
{
    this->enqueue(key, [this, key, value = std::move(value),
                        callback = std::move(callback)] {
        const auto location =
            this->backend_.canSave()
                ? this->locate(key, true)
                : ExpectedStr<Location>(makeUnexpected(READ_ONLY));
        const auto done = [self = QPointer(this), key, callback,
                           lock = location ? location->lock : nullptr](
                              ExpectedStr<void> result) {
            if (lock)
            {
                lock->unlock();
            }
            if (self)
            {
                self->finish(key, [callback, result = std::move(result)] {
                    callback(result);
                });
            }
        };
        if (!location)
        {
            done(makeUnexpected(location.error()));
            return;
        }

        this->backend_.read(
            location->key, location->directory,
            [self = QPointer(this), key, location = *location, value,
             done](ExpectedStr<QString> saved) {
                if (!self)
                {
                    return;
                }
                if (!saved && saved.error() != MISSING)
                {
                    done(makeUnexpected(saved.error()));
                    return;
                }
                const auto previous = saved ? decodeRecord(*saved)
                                            : ExpectedStr<Record>(Record{});
                auto source =
                    legacyFingerprint(QStringSetting::get(plaintextPath(key)));
                if (source.isEmpty() && previous)
                {
                    source = previous->sourceFingerprint;
                }
                if (value || !source.isEmpty())
                {
                    // A removal marker keeps an older process from restoring
                    // a credential it loaded before the migration.
                    self->writeVerified(
                        location,
                        encodeRecord({value.value_or(QString{}), source, true}),
                        [self, key, done](ExpectedStr<void> result) {
                            if (self)
                            {
                                done(result ? self->erasePlaintext(key)
                                            : std::move(result));
                            }
                        });
                    return;
                }
                self->backend_.remove(location.key, location.directory, done);
            });
    });
}

void AccountCredentials::migrateProfile()
{
    if (!this->backend_.canSave())
    {
        return;
    }
    auto keys = std::make_shared<QStringList>();
    for (const auto &field : pajlada::Settings::SettingManager::getObjectKeys(
             "/accountCredentials"))
    {
        const auto key = QString::fromUtf8(QByteArray::fromBase64(
            QByteArray::fromStdString(field), QByteArray::Base64UrlEncoding));
        if ((key.startsWith(u"youtube:") ||
             key.startsWith(u"tiktok-session/")) &&
            plaintextPath(key) == PLAINTEXT_ROOT + field)
        {
            keys->append(key);
        }
    }
    this->migrateNext(keys);
}

void AccountCredentials::migrateNext(const std::shared_ptr<QStringList> &keys)
{
    if (keys->isEmpty())
    {
        return;
    }
    this->read(keys->takeLast(), [self = QPointer(this), keys](auto) {
        if (self)
        {
            self->migrateNext(keys);
        }
    });
}

AccountCredentials &accountCredentials()
{
    static AccountCredentials store;
    return store;
}

}  // namespace chatterino
