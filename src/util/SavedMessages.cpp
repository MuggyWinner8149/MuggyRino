// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "util/SavedMessages.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <array>
#include <optional>
#include <type_traits>
#include <utility>

namespace chatterino {
namespace {

using namespace Qt::Literals::StringLiterals;

constexpr auto MAX_ENTRIES = 500;
constexpr auto MAX_FILE_BYTES = 16 * 1024 * 1024;
constexpr auto MAX_NOTE_LENGTH = 1024;
constexpr auto FORMAT_VERSION = 1;

constexpr auto STRING_FIELDS = std::array{
    std::pair{"key"_L1, &SavedMessage::key},
    std::pair{"messageId"_L1, &SavedMessage::messageId},
    std::pair{"platform"_L1, &SavedMessage::platform},
    std::pair{"channel"_L1, &SavedMessage::channel},
    std::pair{"author"_L1, &SavedMessage::author},
    std::pair{"text"_L1, &SavedMessage::text},
    std::pair{"note"_L1, &SavedMessage::note},
};

QString storePath(const QString &directory, bool featured = false)
{
    if (directory.isEmpty() || !QDir(directory).exists())
    {
        return {};
    }
    return QDir(directory).filePath(featured ? u"featured-messages.json"_s
                                            : u"saved-messages.json"_s);
}

bool isValidChat(const QString &chat)
{
    return !chat.trimmed().isEmpty() && chat.size() <= 2048;
}

bool isValidMessage(const SavedMessage &message)
{
    const auto &platform = message.platform;
    return (platform == "Twitch"_L1 || platform == "Kick"_L1 ||
            platform == "YouTube"_L1 || platform == "TikTok"_L1) &&
           message.messageId.size() <= 256 && message.channel.size() <= 512 &&
           !message.channel.trimmed().isEmpty() &&
           message.author.size() <= 256 &&
           !message.author.trimmed().isEmpty() && message.text.size() <= 8192 &&
           !message.text.trimmed().isEmpty() &&
           message.note.size() <= MAX_NOTE_LENGTH;
}

std::optional<SavedMessage> decodeMessage(const QJsonObject &object)
{
    SavedMessage message;
    for (const auto &[name, member] : STRING_FIELDS)
    {
        const auto value = object.value(name);
        if (!value.isString())
        {
            return std::nullopt;
        }
        message.*member = value.toString();
    }

    const auto sentAt = object.value("sentAt"_L1);
    const QUuid key(message.key);
    if (key.isNull() || key.toString(QUuid::WithoutBraces) != message.key ||
        !sentAt.isString() || !isValidMessage(message))
    {
        return std::nullopt;
    }
    const auto timestamp = sentAt.toString();
    if (!timestamp.isEmpty())
    {
        message.sentAt = QDateTime::fromString(timestamp, Qt::ISODateWithMs);
        if (!message.sentAt.isValid())
        {
            return std::nullopt;
        }
        message.sentAt = message.sentAt.toUTC();
    }
    return message;
}

ExpectedStr<std::vector<SavedMessage>> readMessages(const QString &path,
                                                    bool featured = false)
{
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            u"Saved Messages requires a regular profile file."_s);
    }
    if (!info.exists())
    {
        return std::vector<SavedMessage>{};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return makeUnexpected(u"Could not read Saved Messages."_s);
    }
    const auto size = file.size();
    if (size > MAX_FILE_BYTES)
    {
        return makeUnexpected(
            u"The Saved Messages file exceeds its size limit."_s);
    }
    const auto contents = file.read(size + 1);
    if (file.error() != QFileDevice::NoError || !file.atEnd())
    {
        return makeUnexpected(u"Could not read Saved Messages."_s);
    }
    if (contents.size() > MAX_FILE_BYTES)
    {
        return makeUnexpected(
            u"The Saved Messages file exceeds its size limit."_s);
    }

    const auto document = QJsonDocument::fromJson(contents);
    const auto root = document.object();
    const auto messages = root.value("messages"_L1);
    if (!document.isObject() ||
        root.value("version"_L1).toInt() != FORMAT_VERSION ||
        !messages.isArray())
    {
        return makeUnexpected(
            u"The Saved Messages file is invalid or uses a different format version."_s);
    }
    const auto entries = messages.toArray();
    if (entries.size() > MAX_ENTRIES)
    {
        return makeUnexpected(
            u"The Saved Messages file exceeds its entry limit."_s);
    }

    std::vector<SavedMessage> result;
    result.reserve(static_cast<size_t>(entries.size()));
    QSet<QUuid> seen;
    QSet<QString> featuredChats;
    for (const auto &entry : entries)
    {
        auto message = decodeMessage(entry.toObject());
        if (!message || seen.contains(QUuid(message->key)))
        {
            return makeUnexpected(
                u"The Saved Messages file contains an invalid entry."_s);
        }
        seen.insert(QUuid(message->key));
        if (featured)
        {
            message->featuredIn = entry.toObject().value("featuredIn"_L1).toString();
            if (!isValidChat(message->featuredIn) ||
                featuredChats.contains(message->featuredIn))
            {
                return makeUnexpected(u"The Featured Messages file has an invalid chat."_s);
            }
            featuredChats.insert(message->featuredIn);
        }
        result.push_back(std::move(*message));
    }
    return result;
}

ExpectedStr<void> writeMessages(const QString &path,
                                const std::vector<SavedMessage> &messages)
{
    QJsonArray entries;
    for (const auto &message : messages)
    {
        QJsonObject entry;
        for (const auto &[name, member] : STRING_FIELDS)
        {
            entry.insert(name, message.*member);
        }
        entry.insert("sentAt"_L1,
                     message.sentAt.toUTC().toString(Qt::ISODateWithMs));
        if (!message.featuredIn.isEmpty())
        {
            entry.insert("featuredIn"_L1, message.featuredIn);
        }
        entries.push_back(entry);
    }
    const auto bytes = QJsonDocument(QJsonObject{{"version"_L1, FORMAT_VERSION},
                                                 {"messages"_L1, entries}})
                           .toJson(QJsonDocument::Compact);
    if (bytes.size() > MAX_FILE_BYTES)
    {
        return makeUnexpected(
            u"Saved Messages is full. Remove an entry and try again."_s);
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not write Saved Messages."_s);
    }
    return {};
}

template <typename Edit>
auto updateMessages(const QString &directory, Edit edit, bool featured = false)
    -> std::invoke_result_t<Edit, std::vector<SavedMessage> &, bool &>
{
    const auto path = storePath(directory, featured);
    if (path.isEmpty())
    {
        return makeUnexpected(
            u"The MuggyRino profile folder is unavailable."_s);
    }
    QLockFile lock(path + u".lock"_s);
    if (!lock.tryLock(0))
    {
        return makeUnexpected(
            lock.error() == QLockFile::LockFailedError
                ? u"Saved Messages is busy. Try again."_s
                : u"Could not lock Saved Messages for writing."_s);
    }
    auto messages = readMessages(path, featured);
    if (!messages)
    {
        return makeUnexpected(messages.error());
    }
    bool changed = false;
    auto result = edit(*messages, changed);
    if (result && changed)
    {
        if (auto write = writeMessages(path, *messages); !write)
        {
            return makeUnexpected(write.error());
        }
    }
    return result;
}

bool isSameMessage(const SavedMessage &saved, const SavedMessage &candidate)
{
    if (saved.platform != candidate.platform ||
        saved.channel != candidate.channel)
    {
        return false;
    }
    if (!saved.messageId.isEmpty() || !candidate.messageId.isEmpty())
    {
        return saved.messageId == candidate.messageId;
    }
    return saved.sentAt.isValid() && saved.sentAt == candidate.sentAt &&
           saved.author == candidate.author && saved.text == candidate.text;
}

struct FeaturedMessagesCache {
    QString directory;
    std::vector<SavedMessage> messages;
};

FeaturedMessagesCache &featuredMessagesCache(const QString &directory)
{
    static FeaturedMessagesCache cache;
    if (cache.directory != directory)
    {
        cache.directory = directory;
        const auto path = storePath(directory, true);
        auto messages = readMessages(path, true);
        cache.messages = messages ? std::move(*messages)
                                  : std::vector<SavedMessage>{};
    }
    return cache;
}

ExpectedStr<void> changeFeaturedMessage(
    const QString &directory, const QString &chat,
    std::optional<SavedMessage> message, const QString &expectedKey)
{
    if (!isValidChat(chat) || (message && !isValidMessage(*message)))
    {
        return makeUnexpected(u"This message cannot be featured in this chat."_s);
    }
    auto result = updateMessages(
        directory,
        [&](auto &messages, bool &changed) -> ExpectedStr<std::vector<SavedMessage>> {
            const auto current = std::ranges::find(messages, chat, &SavedMessage::featuredIn);
            if (current != messages.end())
            {
                if (!message && current->key != expectedKey)
                {
                    return makeUnexpected(u"The featured message has changed."_s);
                }
                messages.erase(current);
                changed = true;
            }
            if (message)
            {
                if (messages.size() >= MAX_ENTRIES)
                {
                    return makeUnexpected(u"Unfeature a message before adding another."_s);
                }
                message->key = QUuid::createUuid().toString(QUuid::WithoutBraces);
                message->featuredIn = chat;
                message->note.clear();
                messages.push_back(std::move(*message));
                changed = true;
            }
            return messages;
        },
        true);
    if (!result)
    {
        return makeUnexpected(result.error());
    }
    featuredMessagesCache(directory).messages = std::move(*result);
    featuredChatMessageChanged().invoke(chat);
    return {};
}

}  // namespace

ExpectedStr<std::vector<SavedMessage>> loadSavedMessages(
    const QString &profileDirectory)
{
    const auto path = storePath(profileDirectory);
    if (path.isEmpty())
    {
        return makeUnexpected(
            u"The MuggyRino profile folder is unavailable."_s);
    }
    return readMessages(path);
}

ExpectedStr<SavedMessage> saveChatMessage(const QString &profileDirectory,
                                          SavedMessage message)
{
    if (!isValidMessage(message))
    {
        return makeUnexpected(
            u"The message has missing details or exceeds the allowed length."_s);
    }
    message.sentAt = message.sentAt.toUTC();
    message.featuredIn.clear();
    return updateMessages(
        profileDirectory,
        [&](auto &messages, bool &changed) -> ExpectedStr<SavedMessage> {
            const auto existing =
                std::ranges::find_if(messages, [&](const auto &saved) {
                    return isSameMessage(saved, message);
                });
            if (existing != messages.end())
            {
                return *existing;
            }
            if (messages.size() >= MAX_ENTRIES)
            {
                return makeUnexpected(
                    u"Saved Messages is full. Remove an entry and try again."_s);
            }
            message.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
            messages.insert(messages.begin(), message);
            changed = true;
            return message;
        });
}

ExpectedStr<void> setSavedMessageNote(const QString &profileDirectory,
                                      const QString &key, const QString &note)
{
    if (note.size() > MAX_NOTE_LENGTH)
    {
        return makeUnexpected(u"Notes can be up to 1,024 characters."_s);
    }
    return updateMessages(
        profileDirectory,
        [&](auto &messages, bool &changed) -> ExpectedStr<void> {
            auto entry = std::ranges::find(messages, key, &SavedMessage::key);
            if (entry == messages.end())
            {
                return makeUnexpected(
                    u"This saved message has been removed."_s);
            }
            if (entry->note != note)
            {
                entry->note = note;
                changed = true;
            }
            return {};
        });
}

ExpectedStr<void> removeSavedMessage(const QString &profileDirectory,
                                     const QString &key)
{
    return updateMessages(
        profileDirectory,
        [&](auto &messages, bool &changed) -> ExpectedStr<void> {
            auto entry = std::ranges::find(messages, key, &SavedMessage::key);
            if (entry == messages.end())
            {
                return makeUnexpected(
                    u"This saved message has been removed."_s);
            }
            messages.erase(entry);
            changed = true;
            return {};
        });
}

std::optional<SavedMessage> featuredChatMessage(const QString &profileDirectory,
                                               const QString &chat)
{
    if (!isValidChat(chat))
    {
        return std::nullopt;
    }
    const auto &messages = featuredMessagesCache(profileDirectory).messages;
    const auto match = std::ranges::find(messages, chat, &SavedMessage::featuredIn);
    return match == messages.end() ? std::nullopt
                                   : std::optional<SavedMessage>(*match);
}

ExpectedStr<void> featureChatMessage(const QString &profileDirectory,
                                    const QString &chat, SavedMessage message)
{
    return changeFeaturedMessage(profileDirectory, chat, std::move(message), {});
}

ExpectedStr<void> unfeatureChatMessage(const QString &profileDirectory,
                                      const QString &chat,
                                      const QString &expectedKey)
{
    return changeFeaturedMessage(profileDirectory, chat, std::nullopt,
                                  expectedKey);
}

pajlada::Signals::Signal<const QString &> &featuredChatMessageChanged()
{
    static pajlada::Signals::Signal<const QString &> signal;
    return signal;
}

}  // namespace chatterino
