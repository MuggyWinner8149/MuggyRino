#include "common/SecureCredentials.hpp"

#include "util/PostToThread.hpp"

#include <keychain/keychain.h>
#include <QtConcurrent>

#ifdef Q_OS_WIN
#    include <QCryptographicHash>
#    include <QDir>
#    include <QFile>
#    include <QFileInfo>
#    include <QSaveFile>
#    include <windows.h>
#    include <dpapi.h>
#    include <filesystem>
#    include <limits>
#endif

#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace {

constexpr auto PACKAGE = "app.muggyrino.chat";
constexpr auto SERVICE = "youtube-oauth";

#ifdef Q_OS_WIN

using chatterino::ExpectedStr;
using chatterino::makeUnexpected;

const auto MISSING = QStringLiteral("Credential was not found.");

std::filesystem::file_status protectedFileStatus(const QString &path,
                                                 std::error_code &error)
{
    const auto status =
        std::filesystem::symlink_status(path.toStdWString(), error);
    if (status.type() == std::filesystem::file_type::not_found &&
        error == std::errc::no_such_file_or_directory)
    {
        error.clear();
    }
    return status;
}

ExpectedStr<QString> profileCredentialFile(const QString &profileDirectory,
                                            const std::string &key, bool create)
{
    const auto directory =
        QDir(profileDirectory).filePath(QStringLiteral("provider-credentials"));
    std::error_code error;
    auto status = protectedFileStatus(directory, error);
    if (!error && status.type() == std::filesystem::file_type::not_found)
    {
        if (!create)
        {
            return makeUnexpected(MISSING);
        }
        if (!QDir().mkpath(directory))
        {
            return makeUnexpected(
                QStringLiteral("Could not open the protected credential directory."));
        }
        status = protectedFileStatus(directory, error);
    }
    if (error || !std::filesystem::is_directory(status) ||
        QFileInfo(directory).isJunction())
    {
        return makeUnexpected(
            QStringLiteral("Could not open the protected credential directory."));
    }

    const auto name = QCryptographicHash::hash(QByteArray::fromStdString(key),
                                               QCryptographicHash::Sha256)
                          .toHex();
    auto path = QDir(directory).filePath(QString::fromLatin1(name));
    status = protectedFileStatus(path, error);
    if (error || (std::filesystem::exists(status) &&
                  !std::filesystem::is_regular_file(status)))
    {
        return makeUnexpected(QStringLiteral("Could not open the protected account credential."));
    }
    if (!create && status.type() == std::filesystem::file_type::not_found)
    {
        return makeUnexpected(MISSING);
    }
    return path;
}

ExpectedStr<QByteArray> protectWindowsBytes(QByteArray bytes, const std::string &key,
                                           bool decrypt)
{
    if (quint64(bytes.size()) > (std::numeric_limits<DWORD>::max)())
    {
        return makeUnexpected(QStringLiteral("The account credential is too large."));
    }
    QByteArray binding = QByteArray::fromStdString(key);
    DATA_BLOB input{
        static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE *>(bytes.data())};
    // Bind the blob to this profile entry. DPAPI supplies the encryption and integrity protection.
    DATA_BLOB entropy{static_cast<DWORD>(binding.size()),
                      reinterpret_cast<BYTE *>(binding.data())};
    DATA_BLOB output{};
    const BOOL ok =
        decrypt ? CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr,
                                    CRYPTPROTECT_UI_FORBIDDEN, &output)
                : CryptProtectData(&input, nullptr, &entropy, nullptr, nullptr,
                                   CRYPTPROTECT_UI_FORBIDDEN, &output);
    std::unique_ptr<void, decltype(&LocalFree)> memory(output.pbData, LocalFree);
    if (!decrypt)
    {
        SecureZeroMemory(bytes.data(), static_cast<SIZE_T>(bytes.size()));
    }
    if (!ok)
    {
        return makeUnexpected(
            QStringLiteral("Windows could not access the protected account credential."));
    }
    QByteArray result(reinterpret_cast<const char *>(output.pbData),
                      static_cast<qsizetype>(output.cbData));
    if (decrypt)
    {
        SecureZeroMemory(output.pbData, output.cbData);
    }
    return result;
}

ExpectedStr<QString> readWindowsCredential(const QString &directory,
                                           const std::string &key)
{
    auto path = profileCredentialFile(directory, key, false);
    if (!path)
    {
        return makeUnexpected(path.error());
    }
    QFile file(*path);
    if (!file.open(QIODevice::ReadOnly) ||
        quint64(file.size()) > (std::numeric_limits<DWORD>::max)())
    {
        return makeUnexpected(QStringLiteral("Could not read the protected account credential."));
    }
    auto data = file.readAll();
    if (file.error() != QFileDevice::NoError || !file.atEnd())
    {
        return makeUnexpected(QStringLiteral("Could not read the protected account credential."));
    }
    auto value = protectWindowsBytes(std::move(data), key, true);
    if (!value)
    {
        return makeUnexpected(value.error());
    }
    const auto credential = QString::fromUtf8(*value);
    SecureZeroMemory(value->data(), static_cast<SIZE_T>(value->size()));
    return credential;
}

ExpectedStr<void> writeWindowsCredential(const QString &directory,
                                         const std::string &key,
                                         const std::string &secret)
{
    auto path = profileCredentialFile(directory, key, true);
    if (!path)
    {
        return makeUnexpected(path.error());
    }
    auto encrypted = protectWindowsBytes(QByteArray::fromStdString(secret), key, false);
    if (!encrypted)
    {
        return makeUnexpected(encrypted.error());
    }
    QSaveFile file(*path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(*encrypted) != encrypted->size() || !file.commit())
    {
        return makeUnexpected(
            QStringLiteral("Could not save the protected account credential."));
    }
    return {};
}

ExpectedStr<void> removeWindowsCredential(const QString &directory,
                                          const std::string &key)
{
    auto path = profileCredentialFile(directory, key, false);
    if (!path)
    {
        return path.error() == MISSING ? ExpectedStr<void>{}
                                       : ExpectedStr<void>{makeUnexpected(path.error())};
    }
    if (!QFile::remove(*path))
    {
        return makeUnexpected(
            QStringLiteral("Could not remove the protected account credential."));
    }
    return {};
}

#endif

QString errorText(const keychain::Error &error)
{
    return QString::fromStdString(error.message);
}

QString exceptionText(const std::exception &error)
{
    const auto detail = QString::fromUtf8(error.what()).trimmed();
    return detail.isEmpty()
               ? QStringLiteral("The system credential store failed.")
               : QStringLiteral("The system credential store failed: ") +
                     detail.left(512);
}

struct CredentialLane {
    std::mutex mutex;
    std::deque<std::function<void()>> operations;
    bool workerRunning = false;
};

void drainCredentialLane(const std::shared_ptr<CredentialLane> &lane)
{
    while (true)
    {
        std::function<void()> operation;
        {
            std::scoped_lock lock(lane->mutex);
            if (lane->operations.empty())
            {
                lane->workerRunning = false;
                return;
            }
            operation = std::move(lane->operations.front());
            lane->operations.pop_front();
        }

        try
        {
            operation();
        }
        catch (...)
        {
        }
    }
}

std::shared_ptr<CredentialLane> laneFor(const QString &key)
{
    static std::mutex lanesMutex;
    static std::unordered_map<std::string, std::weak_ptr<CredentialLane>> lanes;
    std::scoped_lock lock(lanesMutex);
    std::erase_if(lanes, [](const auto &entry) {
        return entry.second.expired();
    });
    auto &weak = lanes[key.toStdString()];
    auto lane = weak.lock();
    if (!lane)
    {
        lane = std::make_shared<CredentialLane>();
        weak = lane;
    }
    return lane;
}

void runOrdered(const QString &key, std::function<void()> operation)
{
    auto lane = laneFor(key);
    bool startWorker = false;
    {
        std::scoped_lock lock(lane->mutex);
        lane->operations.push_back(std::move(operation));
        if (!lane->workerRunning)
        {
            lane->workerRunning = true;
            startWorker = true;
        }
    }
    if (startWorker)
    {
        std::ignore = QtConcurrent::run([lane = std::move(lane)] {
            drainCredentialLane(lane);
        });
    }
}

}

namespace chatterino {

void SecureCredentials::read(const QString &key, ReadCallback callback,
                             const QString &profileDirectory)
{
    runOrdered(key, [key = key.toStdString(), profileDirectory,
                     callback = std::move(callback)]() mutable {
        ExpectedStr<QString> result = makeUnexpected(
            QStringLiteral("The system credential store failed."));
        try
        {
#ifdef Q_OS_WIN
            if (!profileDirectory.isEmpty())
            {
                result = readWindowsCredential(profileDirectory, key);
            }
            else
#endif
            {
                Q_UNUSED(profileDirectory);
                keychain::Error error;
                auto secret = keychain::getPassword(PACKAGE, SERVICE, key, error);
                if (error.type == keychain::ErrorType::NotFound)
                {
                    result = makeUnexpected(
                        QStringLiteral("Credential was not found."));
                }
                else if (error)
                {
                    result = makeUnexpected(errorText(error));
                }
                else
                {
                    result = QString::fromStdString(secret);
                }
            }
        }
        catch (const std::exception &error)
        {
            result = makeUnexpected(exceptionText(error));
        }
        catch (...)
        {
        }
        postToGuiThread([callback = std::move(callback),
                         result = std::move(result)]() mutable {
            if (callback)
            {
                callback(std::move(result));
            }
        });
    });
}

void SecureCredentials::write(const QString &key, const QString &secret,
                              WriteCallback callback,
                              const QString &profileDirectory)
{
    runOrdered(key, [key = key.toStdString(), secret = secret.toStdString(),
                     profileDirectory, callback = std::move(callback)]() mutable {
        ExpectedStr<void> result;
        try
        {
#ifdef Q_OS_WIN
            if (!profileDirectory.isEmpty())
            {
                result = writeWindowsCredential(profileDirectory, key, secret);
            }
            else
#endif
            {
                Q_UNUSED(profileDirectory);
                keychain::Error error;
                keychain::setPassword(PACKAGE, SERVICE, key, secret, error);
                if (error)
                {
                    result = makeUnexpected(errorText(error));
                }
            }
        }
        catch (const std::exception &error)
        {
            result = makeUnexpected(exceptionText(error));
        }
        catch (...)
        {
            result = makeUnexpected(
                QStringLiteral("The system credential store failed."));
        }
        postToGuiThread([callback = std::move(callback),
                         result = std::move(result)]() mutable {
            if (callback)
            {
                callback(std::move(result));
            }
        });
    });
}

void SecureCredentials::remove(const QString &key, WriteCallback callback,
                               const QString &profileDirectory)
{
    runOrdered(key, [key = key.toStdString(), profileDirectory,
                     callback = std::move(callback)]() mutable {
        ExpectedStr<void> result;
        try
        {
#ifdef Q_OS_WIN
            if (!profileDirectory.isEmpty())
            {
                result = removeWindowsCredential(profileDirectory, key);
            }
            else
#endif
            {
                Q_UNUSED(profileDirectory);
                keychain::Error error;
                keychain::deletePassword(PACKAGE, SERVICE, key, error);
                if (error && error.type != keychain::ErrorType::NotFound)
                {
                    result = makeUnexpected(errorText(error));
                }
            }
        }
        catch (const std::exception &error)
        {
            result = makeUnexpected(exceptionText(error));
        }
        catch (...)
        {
            result = makeUnexpected(
                QStringLiteral("The system credential store failed."));
        }
        postToGuiThread([callback = std::move(callback),
                         result = std::move(result)]() mutable {
            if (callback)
            {
                callback(std::move(result));
            }
        });
    });
}

}
