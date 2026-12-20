#include "util/BadgeRegistry.hpp"

#include "messages/Emote.hpp"
#include "providers/community/CommunityBadges.hpp"
#include "providers/seventv/eventapi/Dispatch.hpp"
#include "util/Variant.hpp"

#include <QJsonArray>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace {

bool clearIfEquals(auto &map, auto &&key, const auto &expectedID)
{
    const auto it = map.find(std::forward<decltype(key)>(key));
    if (it != map.end() && it->second == expectedID)
    {
        map.erase(it);
        return true;
    }
    return false;
}

bool setIfChanged(auto &map, const auto &key, const auto &id)
{
    if (const auto it = map.find(key); it != map.end() && it->second == id)
    {
        return false;
    }
    map.insert_or_assign(key, id);
    return true;
}

}

namespace chatterino {

std::optional<EmotePtr> BadgeRegistry::getBadge(const UserId &id) const
{
    std::shared_lock lock(this->mutex_);

    auto it = this->badgeMap_.find(id.string);
    if (it != this->badgeMap_.end())
    {
        const auto badge = this->knownBadges_.find(it->second);
        if (badge != this->knownBadges_.end())
        {
            return badge->second;
        }
    }
    return std::nullopt;
}

std::optional<EmotePtr> BadgeRegistry::getKickBadge(uint64_t id) const
{
    std::shared_lock lock(this->mutex_);

    auto it = this->kickBadgeMap_.find(id);
    if (it != this->kickBadgeMap_.end())
    {
        const auto badge = this->knownBadges_.find(it->second);
        if (badge != this->knownBadges_.end())
        {
            return badge->second;
        }
    }
    return std::nullopt;
}

std::optional<EmotePtr> BadgeRegistry::getBadgeByID(const QString &id) const
{
    std::shared_lock lock(this->mutex_);
    const auto badge = this->knownBadges_.find(id);
    if (badge != this->knownBadges_.end())
    {
        return badge->second;
    }
    return std::nullopt;
}

bool BadgeRegistry::isBadgeAssigned(const QString &id) const
{
    std::shared_lock lock(this->mutex_);
    const auto matches = [&](const auto &entry) {
        return entry.second == id;
    };
    return std::ranges::any_of(this->badgeMap_, matches) ||
           std::ranges::any_of(this->kickBadgeMap_, matches);
}

void BadgeRegistry::assignBadgeToUser(const QString &badgeID,
                                      const UserId &userID)
{
    std::unique_lock lock(this->mutex_);
    const bool changed = setIfChanged(this->badgeMap_, userID.string, badgeID);
    lock.unlock();
    if (changed)
    {
        chatbadges::notifyChanged();
    }
}

bool BadgeRegistry::hasBadgeAssignment(const UserId &userID) const
{
    std::shared_lock lock(this->mutex_);
    return this->badgeMap_.contains(userID.string);
}

bool BadgeRegistry::assignBadgeToUserIfMissing(const QString &badgeID,
                                               const UserId &userID)
{
    std::unique_lock lock(this->mutex_);
    const auto inserted = this->badgeMap_.try_emplace(userID.string, badgeID).second;
    lock.unlock();
    if (inserted)
    {
        chatbadges::notifyChanged();
    }
    return inserted;
}

void BadgeRegistry::assignBadgeToUsers(
    const QString &badgeID, std::span<const seventv::eventapi::User> users)
{
    std::unique_lock lock(this->mutex_);
    bool changed = false;

    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           changed |= setIfChanged(this->badgeMap_, u.id, badgeID);
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           changed |= setIfChanged(this->kickBadgeMap_, u.id, badgeID);
                       },
                   },
                   user);
    }
    lock.unlock();
    if (changed)
    {
        chatbadges::notifyChanged();
    }
}

void BadgeRegistry::clearBadgeFromUser(const QString &badgeID,
                                       const UserId &userID)
{
    std::unique_lock lock(this->mutex_);
    const bool changed = clearIfEquals(this->badgeMap_, userID.string, badgeID);
    lock.unlock();
    if (changed)
    {
        chatbadges::notifyChanged();
    }
}

void BadgeRegistry::clearBadgeFromUsers(
    const QString &badgeID, std::span<const seventv::eventapi::User> users)
{
    std::unique_lock lock(this->mutex_);
    bool changed = false;

    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           changed |= clearIfEquals(this->badgeMap_, u.id, badgeID);
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           changed |= clearIfEquals(this->kickBadgeMap_, u.id, badgeID);
                       },
                   },
                   user);
    }
    lock.unlock();
    if (changed)
    {
        chatbadges::notifyChanged();
    }
}

QString BadgeRegistry::registerBadge(const QJsonObject &badgeJson,
                                     bool updateExisting)
{
    const auto badgeID = this->idForBadge(badgeJson);

    std::unique_lock lock(this->mutex_);

    const auto known = this->knownBadges_.find(badgeID);
    if (!updateExisting && known != this->knownBadges_.end())
    {
        return badgeID;
    }

    auto emote = this->createBadge(badgeID, badgeJson);
    if (!emote)
    {
        return badgeID;
    }

    if (known != this->knownBadges_.end() && *known->second == *emote)
    {
        return badgeID;
    }
    this->knownBadges_[badgeID] = std::move(emote);
    lock.unlock();
    chatbadges::notifyChanged();
    return badgeID;
}

}
