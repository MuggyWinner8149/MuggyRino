#include "providers/twitch/TwitchNameHistory.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "providers/twitch/TwitchNameHistoryCache.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <utility>

namespace chatterino {
namespace detail {

TwitchNameHistoryMemoryCache::TwitchNameHistoryMemoryCache(
    qsizetype maxHistories)
    : maxHistories_(std::max<qsizetype>(1, maxHistories))
{
}

void TwitchNameHistoryMemoryCache::rebuildIndexes()
{
    this->userIds_.clear();
    this->currentLogins_.clear();
    this->historicalLogins_.clear();

    for (const auto &history : this->order_)
    {
        const auto userId = history->userId.trimmed();
        if (!userId.isEmpty())
        {
            this->userIds_.insert(userId, history);
        }

        const auto currentLogin =
            normalizeTwitchNameHistoryLogin(history->currentLogin);
        if (!currentLogin.isEmpty())
        {
            this->currentLogins_.insert(currentLogin, history);
        }

        for (const auto &entry : history->entries)
        {
            const auto historicalLogin =
                normalizeTwitchNameHistoryLogin(entry.login);
            if (!historicalLogin.isEmpty())
            {
                this->historicalLogins_.insert(historicalLogin, history);
            }
        }
    }
}

void TwitchNameHistoryMemoryCache::insert(const TwitchNameHistory &history)
{
    TwitchNameHistoryPtr replaced;
    const auto userId = history.userId.trimmed();
    const auto currentLogin =
        normalizeTwitchNameHistoryLogin(history.currentLogin);
    if (!userId.isEmpty())
    {
        replaced = this->findByUserId(userId);
    }
    else if (!currentLogin.isEmpty())
    {
        const auto existing = std::find_if(
            this->order_.rbegin(), this->order_.rend(),
            [&currentLogin](const auto &candidate) {
                return candidate->userId.trimmed().isEmpty() &&
                       normalizeTwitchNameHistoryLogin(
                           candidate->currentLogin) == currentLogin;
            });
        if (existing != this->order_.rend())
        {
            replaced = *existing;
        }
    }
    if (replaced)
    {
        std::erase(this->order_, replaced);
    }

    auto shared = std::make_shared<TwitchNameHistory>(history);
    this->order_.push_back(shared);
    while (static_cast<qsizetype>(this->order_.size()) > this->maxHistories_)
    {
        this->order_.pop_front();
    }
    this->rebuildIndexes();
}

TwitchNameHistoryPtr TwitchNameHistoryMemoryCache::findByUserId(
    const QString &userId) const
{
    return this->userIds_.value(userId.trimmed());
}

TwitchNameHistoryPtr TwitchNameHistoryMemoryCache::findByLogin(
    const QString &login) const
{
    const auto normalized = normalizeTwitchNameHistoryLogin(login);
    if (const auto current = this->currentLogins_.value(normalized))
    {
        return current;
    }
    return this->historicalLogins_.value(normalized);
}

const std::deque<TwitchNameHistoryPtr> &
    TwitchNameHistoryMemoryCache::histories() const
{
    return this->order_;
}

qsizetype TwitchNameHistoryMemoryCache::size() const
{
    return static_cast<qsizetype>(this->order_.size());
}

}  // namespace detail

namespace {

constexpr QStringView NAME_HISTORY_API =
    u"https://logs.zonian.dev/namehistory/%1";
constexpr int NAME_HISTORY_TIMEOUT_MS = 15000;
constexpr qsizetype NAME_HISTORY_MAX_RESPONSE_BYTES = 512 * 1024;
constexpr qsizetype NAME_HISTORY_MAX_RESPONSE_ROWS = 4096;
constexpr int NAME_HISTORY_CACHE_VERSION = 1;
constexpr int NAME_HISTORY_CACHE_TTL_DAYS = 21;
constexpr qsizetype NAME_HISTORY_MAX_CACHED_USERS = 256;
constexpr qint64 NAME_HISTORY_MAX_CACHE_FILE_BYTES = 4 * 1024 * 1024;
constexpr QStringView NAME_HISTORY_CACHE_FILE = u"twitch-name-history.json";

detail::TwitchNameHistoryMemoryCache &nameHistoryCache()
{
    static detail::TwitchNameHistoryMemoryCache cache(
        NAME_HISTORY_MAX_CACHED_USERS);
    return cache;
}

bool &nameHistoryCacheLoaded()
{
    static bool loaded = false;
    return loaded;
}

QDateTime parseNameHistoryTimestamp(const QString &isoTimestamp)
{
    if (isoTimestamp.size() > 48)
    {
        return {};
    }
    auto timestamp = QDateTime::fromString(isoTimestamp, Qt::ISODateWithMs);
    if (!timestamp.isValid())
    {
        timestamp = QDateTime::fromString(isoTimestamp, Qt::ISODate);
    }
    if (!timestamp.isValid() && isoTimestamp.contains('.'))
    {
        auto trimmed = isoTimestamp;
        const auto dotIndex = trimmed.indexOf('.');
        const auto zoneIndex = trimmed.indexOf('Z', dotIndex);
        if (zoneIndex > dotIndex + 4)
        {
            trimmed = trimmed.left(dotIndex + 4) + trimmed.mid(zoneIndex);
            timestamp = QDateTime::fromString(trimmed, Qt::ISODateWithMs);
        }
    }

    return timestamp;
}

QString formatNameHistoryDateOrUnknown(const QDateTime &timestamp)
{
    return timestamp.isValid()
               ? timestamp.toLocalTime().date().toString("MMM d, yyyy")
               : QStringLiteral("Unknown");
}

bool historyMatchesExpectedLogin(const TwitchNameHistory &history,
                                 const QString &expectedCurrentLogin)
{
    const auto expected = normalizeTwitchNameHistoryLogin(expectedCurrentLogin);
    return expected.isEmpty() ||
           (!history.currentLogin.isEmpty() &&
            history.currentLogin.compare(expected, Qt::CaseInsensitive) == 0);
}

bool nameHistoryIsFresh(const TwitchNameHistory &history)
{
    if (!history.fetchedAt.isValid())
    {
        return false;
    }

    const auto now = QDateTime::currentDateTimeUtc();
    if (history.fetchedAt > now.addSecs(5 * 60))
    {
        return false;
    }

    return history.fetchedAt.secsTo(now) <=
           NAME_HISTORY_CACHE_TTL_DAYS * 24 * 60 * 60;
}

void insertNameHistory(const TwitchNameHistory &history)
{
    nameHistoryCache().insert(history);
}

QString nameHistoryCachePath()
{
    return getApp()->getPaths().cacheFilePath(
        NAME_HISTORY_CACHE_FILE.toString());
}

TwitchNameHistory historyFromJson(const QJsonObject &object)
{
    TwitchNameHistory history;
    history.userId = object.value("userId").toString().trimmed();
    history.currentLogin = normalizeTwitchNameHistoryLogin(
        object.value("currentLogin").toString());
    history.fetchedAt =
        parseNameHistoryTimestamp(object.value("fetchedAt").toString());

    const auto entries = object.value("entries").toArray();
    history.entries.reserve(static_cast<size_t>(
        std::min<int>(entries.size(), TWITCH_NAME_HISTORY_LIMIT)));

    QSet<QString> seen;
    for (const auto &value : entries)
    {
        const auto entryObject = value.toObject();
        TwitchNameHistoryEntry entry{
            normalizeTwitchNameHistoryLogin(
                entryObject.value("login").toString()),
            entryObject.value("left").toString(),
            entryObject.value("right").toString(),
        };
        if (entry.login.isEmpty() || entry.leftText.isEmpty() ||
            entry.rightText.isEmpty() || entry.leftText.size() > 32 ||
            entry.rightText.size() > 32 || seen.contains(entry.login))
        {
            continue;
        }
        // Older caches used “Present” for the collector's latest observation.
        if (entry.rightText == QStringLiteral("Present"))
        {
            entry.rightText = QStringLiteral("Unknown");
        }

        seen.insert(entry.login);
        history.entries.push_back(std::move(entry));
        if (static_cast<int>(history.entries.size()) >=
            TWITCH_NAME_HISTORY_LIMIT)
        {
            break;
        }
    }

    return history;
}

QJsonObject historyToJson(const TwitchNameHistory &history)
{
    QJsonArray entries;
    for (const auto &entry : history.entries)
    {
        QJsonObject entryObject;
        entryObject.insert("login", entry.login);
        entryObject.insert("left", entry.leftText);
        entryObject.insert("right", entry.rightText);
        entries.push_back(entryObject);
    }

    QJsonObject object;
    object.insert("userId", history.userId);
    object.insert("currentLogin", history.currentLogin);
    object.insert("fetchedAt",
                  history.fetchedAt.toUTC().toString(Qt::ISODateWithMs));
    object.insert("entries", entries);
    return object;
}

void loadNameHistoryCache()
{
    auto &loaded = nameHistoryCacheLoaded();
    if (loaded)
    {
        return;
    }
    loaded = true;

    QFile file(nameHistoryCachePath());
    if (!file.open(QIODevice::ReadOnly))
    {
        return;
    }
    if (file.size() > NAME_HISTORY_MAX_CACHE_FILE_BYTES)
    {
        return;
    }

    QJsonParseError parseError;
    const auto data = file.read(NAME_HISTORY_MAX_CACHE_FILE_BYTES + 1);
    if (data.size() > NAME_HISTORY_MAX_CACHE_FILE_BYTES)
    {
        return;
    }
    const auto document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        return;
    }

    const auto root = document.object();
    if (root.value("version").toInt() != NAME_HISTORY_CACHE_VERSION)
    {
        return;
    }

    for (const auto &value : root.value("histories").toArray())
    {
        auto history = historyFromJson(value.toObject());
        if (!isTwitchNameHistoryUserId(history.userId) ||
            !nameHistoryIsFresh(history))
        {
            continue;
        }

        insertNameHistory(history);
    }
}

void saveNameHistoryCache()
{
    QJsonArray histories;

    for (const auto &historyPtr : nameHistoryCache().histories())
    {
        if (historyPtr == nullptr)
        {
            continue;
        }

        const auto &history = *historyPtr;
        if (!nameHistoryIsFresh(history))
        {
            continue;
        }

        histories.push_back(historyToJson(history));
    }

    QJsonObject root;
    root.insert("version", NAME_HISTORY_CACHE_VERSION);
    root.insert("histories", histories);

    QSaveFile file(nameHistoryCachePath());
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
    {
        return;
    }
    const auto data = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (data.size() > NAME_HISTORY_MAX_CACHE_FILE_BYTES ||
        file.write(data) != data.size())
    {
        file.cancelWriting();
        return;
    }
    file.commit();
}

void cacheNameHistory(const TwitchNameHistory &history)
{
    loadNameHistoryCache();
    insertNameHistory(history);
    if (getSettings()->isSaveEnabled())
    {
        saveNameHistoryCache();
    }
}

}  // namespace

QString normalizeTwitchNameHistoryLogin(const QString &login)
{
    const auto trimmed = login.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 25 ||
        !std::ranges::all_of(trimmed, [](QChar ch) {
            return (ch >= u'0' && ch <= u'9') || (ch >= u'a' && ch <= u'z') ||
                   (ch >= u'A' && ch <= u'Z') || ch == u'_';
        }))
    {
        return {};
    }
    return trimmed.toLower();
}

bool isTwitchNameHistoryUserId(QStringView userId)
{
    return !userId.isEmpty() && userId.size() <= 20 && userId.front() != u'0' &&
           std::ranges::all_of(userId, [](QChar ch) {
               return ch >= u'0' && ch <= u'9';
           });
}

std::optional<TwitchNameHistory> detail::parseTwitchNameHistoryResponse(
    const QJsonValue &response, const QString &userId,
    const QString &confirmedCurrentLogin)
{
    if (!response.isArray() || !isTwitchNameHistoryUserId(userId))
    {
        return std::nullopt;
    }
    const auto rows = response.toArray();
    if (rows.size() > NAME_HISTORY_MAX_RESPONSE_ROWS)
    {
        return std::nullopt;
    }

    struct Observation {
        QString login;
        QDateTime firstSeen;
        QDateTime lastSeen;
    };
    std::vector<Observation> observations;
    observations.reserve(static_cast<size_t>(rows.size()));
    for (const auto &row : rows)
    {
        const auto fields = row.toObject();
        const auto login = normalizeTwitchNameHistoryLogin(
            fields.value("user_login").toString());
        if (login.isEmpty())
        {
            continue;
        }
        auto first = parseNameHistoryTimestamp(
            fields.value("first_timestamp").toString());
        auto last = parseNameHistoryTimestamp(
            fields.value("last_timestamp").toString());
        if (first.isValid() && last.isValid() && first > last)
        {
            first = {};
        }
        observations.push_back({login, std::move(first), std::move(last)});
    }
    if (!rows.isEmpty() && observations.empty())
    {
        return std::nullopt;
    }
    std::stable_sort(
        observations.begin(), observations.end(),
        [](const auto &left, const auto &right) {
            if (left.lastSeen.isValid() != right.lastSeen.isValid())
            {
                return left.lastSeen.isValid();
            }
            return left.lastSeen > right.lastSeen;
        });

    TwitchNameHistory history;
    history.userId = userId;
    history.currentLogin =
        normalizeTwitchNameHistoryLogin(confirmedCurrentLogin);
    history.fetchedAt = QDateTime::currentDateTimeUtc();
    if (history.currentLogin.isEmpty() && !observations.empty() &&
        observations.front().lastSeen.isValid())
    {
        // The ID-only command has no Helix login. Index the latest observation,
        // but keep its dates as observations rather than marking it current.
        history.currentLogin = observations.front().login;
    }
    QSet<QString> seen;
    history.entries.reserve(
        std::min(observations.size(), size_t(TWITCH_NAME_HISTORY_LIMIT)));
    for (const auto &entry : observations)
    {
        if (seen.contains(entry.login))
        {
            continue;
        }
        seen.insert(entry.login);
        history.entries.push_back(
            {entry.login, formatNameHistoryDateOrUnknown(entry.firstSeen),
             formatNameHistoryDateOrUnknown(entry.lastSeen)});
        if (history.entries.size() == TWITCH_NAME_HISTORY_LIMIT)
        {
            break;
        }
    }
    return history;
}

std::optional<TwitchNameHistory> getCachedTwitchNameHistory(
    const QString &userId, const QString &expectedCurrentLogin)
{
    loadNameHistoryCache();

    const auto trimmedUserId = userId.trimmed();
    const auto &cache = nameHistoryCache();
    if (!trimmedUserId.isEmpty())
    {
        if (!isTwitchNameHistoryUserId(trimmedUserId))
        {
            return std::nullopt;
        }
        if (const auto history = cache.findByUserId(trimmedUserId);
            history != nullptr && nameHistoryIsFresh(*history) &&
            historyMatchesExpectedLogin(*history, expectedCurrentLogin))
        {
            return *history;
        }

        return std::nullopt;
    }
    if (!expectedCurrentLogin.trimmed().isEmpty())
    {
        if (const auto history = cache.findByLogin(expectedCurrentLogin);
            history != nullptr && nameHistoryIsFresh(*history) &&
            historyMatchesExpectedLogin(*history, expectedCurrentLogin))
        {
            return *history;
        }
    }

    return std::nullopt;
}

void fetchTwitchNameHistoryByUserId(
    const QString &userId, const QString &requestedLogin,
    std::function<void(TwitchNameHistory)> successCallback,
    std::function<void(const QString &)> failureCallback)
{
    const auto trimmedUserId = userId.trimmed();
    if (!isTwitchNameHistoryUserId(trimmedUserId))
    {
        failureCallback(QStringLiteral("A valid Twitch user ID is required"));
        return;
    }
    if (getApp()->getArgs().safeMode)
    {
        failureCallback(QStringLiteral(
            "Username history requests are disabled in Safe Mode"));
        return;
    }

    const auto url = QUrl(NAME_HISTORY_API.toString().arg(trimmedUserId));

    NetworkRequest(url)
        .timeout(NAME_HISTORY_TIMEOUT_MS)
        .maximumResponseSize(NAME_HISTORY_MAX_RESPONSE_BYTES)
        .followRedirects(false)
        .header("Accept", "application/json")
        .header("User-Agent", "MuggyRino")
        .attribute(QNetworkRequest::CookieLoadControlAttribute,
                   QNetworkRequest::Manual)
        .attribute(QNetworkRequest::CookieSaveControlAttribute,
                   QNetworkRequest::Manual)
        .attribute(QNetworkRequest::AuthenticationReuseAttribute,
                   QNetworkRequest::Manual)
        .onSuccess([trimmedUserId, requestedLogin,
                    successCallback = std::move(successCallback),
                    failureCallback](const NetworkResult &result) mutable {
            auto history = detail::parseTwitchNameHistoryResponse(
                result.parseJsonValue(), trimmedUserId, requestedLogin);
            if (result.status() != 200 || !history)
            {
                failureCallback(
                    QStringLiteral("Unexpected username history response"));
                return;
            }
            cacheNameHistory(*history);
            successCallback(std::move(*history));
        })
        .onError([failureCallback =
                      std::move(failureCallback)](const NetworkResult &result) {
            failureCallback(result.formatError());
        })
        .execute();
}

}  // namespace chatterino
