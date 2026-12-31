#pragma once

#include "util/Expected.hpp"

#include <QString>

#include <functional>

namespace chatterino {

class SecureCredentials
{
public:
    using ReadCallback = std::function<void(ExpectedStr<QString>)>;
    using WriteCallback = std::function<void(ExpectedStr<void>)>;

    // New provider credentials use the system store. On Windows, whose
    // Credential Manager has a smaller entry limit, use user-bound DPAPI
    // blobs in the supplied profile directory.
    static void read(const QString &key, ReadCallback callback,
                     const QString &profileDirectory = {});
    static void write(const QString &key, const QString &secret,
                      WriteCallback callback, const QString &profileDirectory = {});
    static void remove(const QString &key, WriteCallback callback,
                       const QString &profileDirectory = {});
};

}
