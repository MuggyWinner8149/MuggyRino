// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "common/SecureCredentials.hpp"

#include <QHash>
#include <QObject>
#include <QStringList>

#include <deque>
#include <memory>
#include <optional>

class QLockFile;

namespace chatterino {

class AccountCredentials : public QObject
{
public:
    using ReadCallback = SecureCredentials::ReadCallback;
    using WriteCallback = SecureCredentials::WriteCallback;
    struct Backend {
        std::function<bool()> save;
        std::function<bool()> canSave;
        std::function<QString()> profileDirectory;
        std::function<void(const QString &, const QString &, ReadCallback)>
            read;
        std::function<void(const QString &, const QString &, const QString &,
                           WriteCallback)>
            write;
        std::function<void(const QString &, const QString &, WriteCallback)>
            remove;
    };

    explicit AccountCredentials(Backend backend = {});
    void read(const QString &key, ReadCallback callback);
    void write(const QString &key, const QString &value,
               WriteCallback callback);
    void remove(const QString &key, WriteCallback callback);
    void migrateProfile();

private:
    struct Location {
        QString key;
        QString directory;
        std::shared_ptr<QLockFile> lock;
    };

    ExpectedStr<Location> locate(const QString &key, bool writable,
                                 bool createProfile = true) const;
    ExpectedStr<void> erasePlaintext(const QString &key);
    void change(const QString &key, std::optional<QString> value,
                WriteCallback callback);
    void enqueue(const QString &key, std::function<void()> operation);
    void finish(const QString &key, std::function<void()> callback);
    void writeVerified(const Location &location, const QString &record,
                       WriteCallback callback);
    void migrateNext(const std::shared_ptr<QStringList> &keys);

    Backend backend_;
    QHash<QString, std::deque<std::function<void()>>> pending_;
};

AccountCredentials &accountCredentials();

}  // namespace chatterino
