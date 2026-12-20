#pragma once

#include "util/BadgeRegistry.hpp"

#include <QCache>
#include <QJsonObject>
#include <QSet>
#include <QTimer>

#include <chrono>
#include <memory>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

class SeventvBadges : public BadgeRegistry
{
public:
    SeventvBadges();
    void loadBadgeByID(const QString &id);
    void requestTwitchUserBadge(const QString &userID);

protected:
    QString idForBadge(const QJsonObject &badgeJson) const override;
    EmotePtr createBadge(const QString &id,
                         const QJsonObject &badgeJson) const override;

private:
    void loadPendingBadges();
    void lookupPendingTwitchUsers();

    QTimer fetchTimer_;
    QSet<QString> pendingBadges_;
    QSet<QString> deferredBadges_;
    bool loading_ = false;
    QTimer twitchLookupTimer_;
    QSet<QString> pendingTwitchUsers_;
    QCache<QString, std::chrono::steady_clock::time_point> twitchLookupExpiry_{4096};
    bool lookingUpTwitchUsers_ = false;
};

}
