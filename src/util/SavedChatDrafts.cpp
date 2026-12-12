// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/SavedChatDrafts.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

#include <algorithm>

namespace chatterino {
namespace {

using namespace Qt::Literals::StringLiterals;

constexpr int FORMAT_VERSION = 1;
constexpr qsizetype MAX_DRAFTS = 128;
constexpr qsizetype MAX_KEY_LENGTH = 2048;
constexpr qint64 MAX_FILE_SIZE = 4 * 1024 * 1024;

ExpectedStr<QString> draftPath(const QString &directory)
{
    const QFileInfo entry(directory);
    if (directory.isEmpty() || !entry.isDir() || entry.isSymLink())
    {
        return makeUnexpected(
            u"The MuggyRino profile folder is unavailable."_s);
    }
    return QDir(directory).filePath(u"saved-chat-drafts.json"_s);
}

bool isFingerprint(QStringView key)
{
    return key.size() == 64 && std::ranges::all_of(key, [](QChar ch) {
               return (ch >= u'0' && ch <= u'9') || (ch >= u'a' && ch <= u'f');
           });
}

QString fingerprint(QStringView destinationKey)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(destinationKey.toUtf8(),
                                 QCryptographicHash::Sha256)
            .toHex());
}

ExpectedStr<QJsonObject> readDrafts(const QString &path)
{
    const QFileInfo entry(path);
    if (entry.isSymLink() || (entry.exists() && !entry.isFile()))
    {
        return makeUnexpected(
            u"Saved drafts require a regular profile file."_s);
    }
    if (!entry.exists())
    {
        return QJsonObject{};
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return makeUnexpected(u"Could not read saved drafts."_s);
    }
    const auto bytes = file.read(MAX_FILE_SIZE + 1);
    if (file.error() != QFileDevice::NoError)
    {
        return makeUnexpected(u"Could not read saved drafts."_s);
    }
    if (bytes.size() > MAX_FILE_SIZE || !file.atEnd())
    {
        return makeUnexpected(
            u"The saved drafts file exceeds its size limit."_s);
    }

    const auto document = QJsonDocument::fromJson(bytes);
    const auto root = document.object();
    const auto content = root.value("drafts"_L1);
    if (!document.isObject() ||
        root.value("version"_L1).toInt() != FORMAT_VERSION ||
        !content.isObject())
    {
        return makeUnexpected(
            u"The saved drafts file is invalid or uses another format."_s);
    }

    auto drafts = content.toObject();
    if (drafts.size() > MAX_DRAFTS)
    {
        return makeUnexpected(u"The saved drafts file has too many drafts."_s);
    }
    for (auto it = drafts.constBegin(); it != drafts.constEnd(); ++it)
    {
        if (!isFingerprint(it.key()) || !it.value().isString() ||
            !isSavableChatDraft(it.value().toString()))
        {
            return makeUnexpected(
                u"The saved drafts file contains an invalid draft."_s);
        }
    }
    return drafts;
}

ExpectedStr<void> writeDrafts(const QString &path, const QJsonObject &drafts)
{
    const auto bytes = QJsonDocument(QJsonObject{{"version"_L1, FORMAT_VERSION},
                                                 {"drafts"_L1, drafts}})
                           .toJson(QJsonDocument::Compact);
    if (bytes.size() > MAX_FILE_SIZE)
    {
        return makeUnexpected(
            u"Saved drafts are full. Remove a draft and try again."_s);
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not write saved drafts."_s);
    }
    return {};
}

}  // namespace

bool isSavableChatDraft(QStringView text)
{
    const auto trimmed = text.trimmed();
    const bool dotWhisper = trimmed.startsWith(u".w", Qt::CaseInsensitive) &&
                            (trimmed.size() == 2 || trimmed[2].isSpace());
    return text.size() <= SAVED_CHAT_DRAFT_LIMIT && !trimmed.isEmpty() &&
           !trimmed.startsWith(u'/') && !dotWhisper && !text.contains(u'\0');
}

ExpectedStr<QString> loadSavedChatDraft(const QString &profileDirectory,
                                        QStringView destinationKey)
{
    if (destinationKey.isEmpty() || destinationKey.size() > MAX_KEY_LENGTH)
    {
        return makeUnexpected(
            u"Choose a room and account to use saved drafts."_s);
    }
    const auto path = draftPath(profileDirectory);
    if (!path)
    {
        return makeUnexpected(path.error());
    }
    const auto drafts = readDrafts(*path);
    if (!drafts)
    {
        return makeUnexpected(drafts.error());
    }
    return drafts->value(fingerprint(destinationKey)).toString();
}

ExpectedStr<void> replaceSavedChatDraft(const QString &profileDirectory,
                                        QStringView destinationKey,
                                        QStringView expected,
                                        QStringView replacement)
{
    if (destinationKey.isEmpty() || destinationKey.size() > MAX_KEY_LENGTH)
    {
        return makeUnexpected(
            u"Choose a room and account to use saved drafts."_s);
    }
    if (!replacement.isEmpty() && !isSavableChatDraft(replacement))
    {
        return makeUnexpected(
            u"Save up to %1 characters of regular chat text."_s.arg(
                SAVED_CHAT_DRAFT_LIMIT));
    }
    const auto path = draftPath(profileDirectory);
    if (!path)
    {
        return makeUnexpected(path.error());
    }

    QLockFile lock(*path + u".lock"_s);
    if (!lock.tryLock(0))
    {
        return makeUnexpected(
            lock.error() == QLockFile::LockFailedError
                ? u"Saved drafts are busy. Try again."_s
                : u"Could not lock saved drafts for writing."_s);
    }
    auto drafts = readDrafts(*path);
    if (!drafts)
    {
        return makeUnexpected(drafts.error());
    }

    const auto key = fingerprint(destinationKey);
    const auto old = drafts->value(key).toString();
    if (old != expected)
    {
        return makeUnexpected(
            u"The saved draft changed. Reopen the menu and try again."_s);
    }
    if (old == replacement)
    {
        return {};
    }
    if (replacement.isEmpty())
    {
        drafts->remove(key);
    }
    else if (old.isEmpty() && drafts->size() >= MAX_DRAFTS)
    {
        return makeUnexpected(
            u"Saved drafts are full. Remove a draft and try again."_s);
    }
    else
    {
        drafts->insert(key, replacement.toString());
    }
    return writeDrafts(*path, *drafts);
}

}  // namespace chatterino
