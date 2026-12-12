// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/ChatterLabels.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

#include <algorithm>

namespace chatterino {
namespace {

constexpr qsizetype MAX_RECORDS = 500;
constexpr qint64 MAX_BYTES = 384 * 1024;

QString pathFor(const QString &directory)
{
    const QFileInfo info(directory);
    if (directory.isEmpty() || !info.isDir() || info.isSymLink())
    {
        return {};
    }
    return QDir(directory).filePath(QStringLiteral("chatter-labels.json"));
}

QString identity(const QString &platform, QString author)
{
    if (platform != QStringLiteral("Twitch") &&
        platform != QStringLiteral("Kick") &&
        platform != QStringLiteral("YouTube") &&
        platform != QStringLiteral("TikTok"))
    {
        return {};
    }
    author = author.trimmed();
    if (author.isEmpty() || author.size() > 256 ||
        std::ranges::any_of(author, [](QChar character) {
            return character.isSpace() ||
                   character.category() == QChar::Other_Control;
        }))
    {
        return {};
    }
    if (platform != QStringLiteral("YouTube"))
    {
        if (author.startsWith(u'@'))
        {
            author.remove(0, 1);
        }
        author = author.toCaseFolded();
    }
    return author.isEmpty() ? QString{} : platform + u':' + author;
}

ExpectedStr<ChatterLabels> readLabels(const QString &path)
{
    if (path.isEmpty())
    {
        return makeUnexpected(QStringLiteral("The MuggyRino profile folder is unavailable."));
    }
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(QStringLiteral("Chatter labels require a regular profile file."));
    }
    if (!info.exists())
    {
        return ChatterLabels{};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_BYTES)
    {
        return makeUnexpected(QStringLiteral("Could not read chatter labels."));
    }
    const auto bytes = file.read(MAX_BYTES + 1);
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto values = root.value("labels");
    if (bytes.size() > MAX_BYTES || !file.atEnd() ||
        file.error() != QFileDevice::NoError || root.value("version").toInt() != 1 ||
        !values.isArray() || values.toArray().size() > MAX_RECORDS)
    {
        return makeUnexpected(QStringLiteral("The chatter labels file is invalid."));
    }
    ChatterLabels labels;
    for (const auto &value : values.toArray())
    {
        const auto object = value.toObject();
        ChatterLabel label{object.value("platform").toString(),
                           object.value("author").toString(),
                           object.value("name").toString()};
        const auto key = identity(label.platform, label.author);
        if (key.isEmpty() || label.name.simplified().isEmpty() ||
            label.name.size() > 80 || labels.contains(key))
        {
            return makeUnexpected(QStringLiteral("The chatter labels file has an invalid or duplicate account."));
        }
        labels.insert(key, std::move(label));
    }
    return labels;
}

}  // namespace

pajlada::Signals::Signal<const QString &> &chatterLabelsChanged()
{
    static pajlada::Signals::Signal<const QString &> signal;
    return signal;
}

ExpectedStr<ChatterLabels> loadChatterLabels(const QString &directory)
{
    return readLabels(pathFor(directory));
}

QString chatterLabelFor(const ChatterLabels &labels, const QString &platform,
                       const QString &author)
{
    const auto found = labels.constFind(identity(platform, author));
    return found != labels.cend() ? found->name : QString{};
}

ExpectedStr<void> setChatterLabel(const QString &directory, ChatterLabel label)
{
    const auto path = pathFor(directory);
    const auto key = identity(label.platform, label.author);
    label.name = label.name.simplified();
    label.author = label.author.trimmed();
    if (path.isEmpty() || key.isEmpty() || label.name.size() > 80)
    {
        return makeUnexpected(QStringLiteral("Enter a valid platform, account name, and label up to 80 characters."));
    }

    {
        QLockFile lock(path + QStringLiteral(".lock"));
        if (!lock.tryLock(0))
        {
            return makeUnexpected(QStringLiteral("Chatter labels are busy or unwritable."));
        }
        auto labels = readLabels(path);
        if (!labels)
        {
            return makeUnexpected(labels.error());
        }
        if (label.name.isEmpty())
        {
            labels->remove(key);
        }
        else
        {
            if (!labels->contains(key) && labels->size() >= MAX_RECORDS)
            {
                return makeUnexpected(QStringLiteral("You can label up to 500 accounts."));
            }
            labels->insert(key, std::move(label));
        }
        QJsonArray array;
        auto keys = labels->keys();
        std::ranges::sort(keys);
        for (const auto &savedKey : keys)
        {
            const auto &saved = labels->constFind(savedKey).value();
            array.append(QJsonObject{{"platform", saved.platform},
                                     {"author", saved.author}, {"name", saved.name}});
        }
        const auto bytes = QJsonDocument(QJsonObject{{"version", 1}, {"labels", array}})
                               .toJson(QJsonDocument::Compact);
        QSaveFile file(path);
        if (bytes.size() > MAX_BYTES || !file.open(QIODevice::WriteOnly) ||
            !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
            file.write(bytes) != bytes.size() || !file.commit())
        {
            return makeUnexpected(QStringLiteral("Could not save chatter labels."));
        }
    }
    chatterLabelsChanged().invoke(directory);
    return {};
}

}  // namespace chatterino
