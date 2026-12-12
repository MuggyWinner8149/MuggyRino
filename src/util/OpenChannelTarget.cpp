// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
// SPDX-License-Identifier: MIT

#include "util/OpenChannelTarget.hpp"

#include "common/Literals.hpp"
#include "providers/tiktok/TikTokTypes.hpp"

#include <QRegularExpression>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <initializer_list>

namespace chatterino {
namespace {

using namespace literals;

bool isOneOf(QStringView value, std::initializer_list<QStringView> options)
{
    return std::ranges::find(options, value) != options.end();
}

std::optional<OpenChannelTarget> parseTwitchChannel(const QStringList &parts)
{
    const bool popout = parts.size() == 3 && parts[0] == u"popout" &&
                        parts[2] == u"chat";
    if (!popout && parts.size() != 1)
    {
        return std::nullopt;
    }

    static const QRegularExpression login(u"^[a-z0-9_]{1,25}$"_s);
    const auto name = parts[popout ? 1 : 0].toLower();
    if (!login.match(name).hasMatch() ||
        isOneOf(name, {u"about", u"activate", u"api", u"apps", u"bits",
                       u"broadcast", u"checkout", u"clips", u"collections",
                       u"creatorcamp", u"dashboard", u"directory", u"drops",
                       u"downloads", u"embed", u"friends", u"inventory",
                       u"jobs", u"login", u"messages", u"moderator", u"p",
                       u"partners", u"payments", u"popout", u"prime", u"privacy",
                       u"products", u"search", u"security", u"settings",
                       u"signup", u"store", u"subscriptions", u"team", u"tos",
                       u"turbo", u"user", u"users", u"videos", u"wallet"}))
    {
        return std::nullopt;
    }
    return OpenChannelTarget{OpenChannelPlatform::Twitch, name};
}

std::optional<OpenChannelTarget> parseKickChannel(const QStringList &parts)
{
    const bool popout = parts.size() == 3 && parts[0] == u"popout" &&
                        parts[2] == u"chat";
    if (!popout && parts.size() != 1)
    {
        return std::nullopt;
    }

    static const QRegularExpression login(u"^[a-z0-9_-]{1,32}$"_s);
    const auto name = parts[popout ? 1 : 0].toLower();
    if (!login.match(name).hasMatch() ||
        isOneOf(name, {u"about", u"api", u"browse", u"categories", u"category",
                       u"clips", u"community", u"contact", u"creator-dashboard",
                       u"dashboard", u"developers", u"following", u"help",
                       u"login", u"partnerships", u"popout", u"privacy",
                       u"search", u"settings", u"signup", u"subscriptions",
                       u"team", u"terms", u"videos", u"wallet"}))
    {
        return std::nullopt;
    }
    return OpenChannelTarget{OpenChannelPlatform::Kick, name};
}

std::optional<OpenChannelTarget> parseYouTubeVideo(const QString &id)
{
    static const QRegularExpression videoId(u"^[a-zA-Z0-9_-]{11}\\z"_s);
    if (!videoId.match(id).hasMatch())
    {
        return std::nullopt;
    }
    return OpenChannelTarget{OpenChannelPlatform::YouTube,
                             u"https://www.youtube.com/watch?v="_s + id};
}

std::optional<OpenChannelTarget> parseYouTubeChannel(const QUrl &url,
                                                     const QStringList &parts)
{
    const auto &first = parts.front();
    if (parts.size() == 1 &&
        isOneOf(first, {u"watch", u"live_chat", u"live_chat_replay"}))
    {
        const QUrlQuery query(url);
        const auto videos = query.allQueryItemValues(u"v"_s, QUrl::FullyDecoded);
        return videos.size() == 1 ? parseYouTubeVideo(videos.front())
                                  : std::nullopt;
    }
    if (parts.size() == 2 && isOneOf(first, {u"live", u"embed", u"shorts"}))
    {
        return parseYouTubeVideo(parts[1]);
    }

    const bool hasChannelId = first == u"channel";
    const auto sourceLength = hasChannelId ? 2 : 1;
    const bool hasKnownSubpage =
        parts.size() == sourceLength + 1 &&
        isOneOf(parts.back(), {u"about", u"community", u"featured", u"live",
                               u"playlists", u"posts", u"shorts", u"streams",
                               u"videos"});
    if (parts.size() != sourceLength && !hasKnownSubpage)
    {
        return std::nullopt;
    }

    if (hasChannelId)
    {
        static const QRegularExpression channelId(u"^UC[a-zA-Z0-9_-]{22}$"_s);
        if (!channelId.match(parts[1]).hasMatch())
        {
            return std::nullopt;
        }
        return OpenChannelTarget{OpenChannelPlatform::YouTube,
                                 u"https://www.youtube.com/channel/"_s + parts[1]};
    }

    static const QRegularExpression handle(
        u"^@[\\p{L}\\p{M}\\p{N}_.·-]{1,30}$"_s);
    if (handle.match(first).hasMatch())
    {
        return OpenChannelTarget{OpenChannelPlatform::YouTube,
                                 u"https://www.youtube.com/"_s + first};
    }
    return std::nullopt;
}

}  // namespace

std::optional<OpenChannelTarget> parseOpenChannelLink(QStringView input)
{
    input = input.trimmed();
    if (input.isEmpty() || input.size() > 4096)
    {
        return std::nullopt;
    }
    const QUrl url(input.contains(u"://") ? input.toString()
                                           : u"https://"_s + input,
                   QUrl::StrictMode);
    if (!url.isValid() || !isOneOf(url.scheme(), {u"http", u"https"}) ||
        url.authority().contains(u'@') || url.port() != -1)
    {
        return std::nullopt;
    }

    const auto encodedPath = url.path(QUrl::FullyEncoded);
    if (encodedPath.contains(u"%2f", Qt::CaseInsensitive) ||
        encodedPath.contains(u"%5c", Qt::CaseInsensitive))
    {
        return std::nullopt;
    }
    auto path = url.path(QUrl::FullyDecoded);
    if (!path.startsWith(u'/') || path.contains(u"//") ||
        std::ranges::any_of(path, [](QChar character) {
            return character.isSpace() ||
                   character.category() == QChar::Other_Control;
        }))
    {
        return std::nullopt;
    }
    if (path.endsWith(u'/'))
    {
        path.chop(1);
    }
    if (path.isEmpty())
    {
        return std::nullopt;
    }
    const auto parts = path.sliced(1).split(u'/');

    const auto host = url.host();
    if (isOneOf(host, {u"twitch.tv", u"www.twitch.tv", u"m.twitch.tv"}))
    {
        return parseTwitchChannel(parts);
    }
    if (isOneOf(host, {u"kick.com", u"www.kick.com"}))
    {
        return parseKickChannel(parts);
    }
    if (isOneOf(host, {u"youtube.com", u"www.youtube.com", u"m.youtube.com"}))
    {
        return parseYouTubeChannel(url, parts);
    }
    if (host == u"youtu.be" && parts.size() == 1)
    {
        return parseYouTubeVideo(parts.front());
    }
    if (isOneOf(host, {u"tiktok.com", u"www.tiktok.com", u"m.tiktok.com"}) &&
        parts.front().startsWith(u'@') &&
        (parts.size() == 1 || (parts.size() == 2 && parts[1] == u"live")))
    {
        if (const auto handle = normalizeTikTokHandle(parts.front()))
        {
            return OpenChannelTarget{OpenChannelPlatform::TikTok, *handle};
        }
    }
    return std::nullopt;
}

}  // namespace chatterino
