// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/PaletteFavorites.hpp"

#include "common/Literals.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>

namespace chatterino {
namespace {

using namespace literals;

constexpr qsizetype MAX_FAVORITES = 160;
constexpr qint64 MAX_BYTES = 32 * 1024;

QString storePath(const QString &directory)
{
    const QFileInfo info(directory);
    if (directory.isEmpty() || !info.isDir() || info.isSymLink())
    {
        return {};
    }
    return QDir(directory).filePath(u"palette-favorites.json"_s);
}

bool validId(const QString &id)
{
    if (id.startsWith("command:"_L1))
    {
        const auto key = id.sliced(8);
        const QUuid uuid(key);
        return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == key;
    }
    if (!id.startsWith("builtin:"_L1) || id.size() <= 8 || id.size() > 80)
    {
        return false;
    }
    return std::ranges::all_of(QStringView(id).sliced(8), [](QChar ch) {
        return (ch >= u'a' && ch <= u'z') || (ch >= u'0' && ch <= u'9') ||
               ch == u'-';
    });
}

ExpectedStr<QStringList> readFavorites(const QString &path)
{
    if (path.isEmpty())
    {
        return makeUnexpected(u"The MuggyRino profile is unavailable."_s);
    }
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            u"Pinned commands require a regular profile file."_s);
    }
    if (!info.exists())
    {
        return QStringList{};
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_BYTES)
    {
        return makeUnexpected(u"Could not read pinned commands."_s);
    }
    const auto bytes = file.read(MAX_BYTES + 1);
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto pins = root.value("pins"_L1).toArray();
    if (bytes.size() > MAX_BYTES || file.error() != QFileDevice::NoError ||
        root.value("version"_L1).toDouble() != 1 ||
        !root.value("pins"_L1).isArray() || pins.size() > MAX_FAVORITES)
    {
        return makeUnexpected(u"The pinned commands file is invalid."_s);
    }
    QStringList favorites;
    for (const auto &pin : pins)
    {
        const auto id = pin.toString();
        if (!validId(id) || favorites.contains(id))
        {
            return makeUnexpected(u"The pinned commands file is invalid."_s);
        }
        favorites.append(id);
    }
    return favorites;
}

template <typename Edit>
ExpectedStr<void> editFavorites(const QString &directory, const QString &id,
                                Edit edit)
{
    const auto path = storePath(directory);
    if (path.isEmpty() || !validId(id))
    {
        return makeUnexpected(u"Could not update this pinned command."_s);
    }
    QLockFile lock(path + u".lock"_s);
    if (!lock.tryLock(0))
    {
        return makeUnexpected(
            u"Pinned commands are busy. Try again in a moment."_s);
    }
    auto favorites = readFavorites(path);
    if (!favorites)
    {
        return makeUnexpected(favorites.error());
    }
    const auto original = *favorites;
    if (auto result = edit(*favorites); !result)
    {
        return result;
    }
    if (*favorites == original)
    {
        return {};
    }
    const auto bytes =
        QJsonDocument(
            QJsonObject{{"version"_L1, 1},
                        {"pins"_L1, QJsonArray::fromStringList(*favorites)}})
            .toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not save pinned commands."_s);
    }
    return {};
}

}  // namespace

ExpectedStr<QStringList> loadPaletteFavorites(const QString &directory)
{
    return readFavorites(storePath(directory));
}

ExpectedStr<void> setPaletteFavorite(const QString &directory,
                                     const QString &id, bool pinned)
{
    return editFavorites(directory, id, [&](QStringList &favorites) -> ExpectedStr<void> {
        if (!pinned)
        {
            favorites.removeAll(id);
        }
        else if (!favorites.contains(id))
        {
            if (favorites.size() >= MAX_FAVORITES)
            {
                return makeUnexpected(u"Unpin a command before pinning another."_s);
            }
            favorites.append(id);
        }
        return {};
    });
}

ExpectedStr<void> movePaletteFavorite(const QString &directory,
                                     const QString &id, int direction)
{
    if (direction != -1 && direction != 1)
    {
        return makeUnexpected(u"Choose whether to move the tool up or down."_s);
    }
    return editFavorites(directory, id, [&](QStringList &favorites) -> ExpectedStr<void> {
        const auto index = favorites.indexOf(id);
        const auto next = index + direction;
        if (index >= 0 && next >= 0 && next < favorites.size())
        {
            favorites.swapItemsAt(index, next);
        }
        return {};
    });
}

}  // namespace chatterino
