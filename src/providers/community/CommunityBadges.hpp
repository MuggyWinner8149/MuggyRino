// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/signalholder.hpp>
#include <pajlada/signals/signal.hpp>
#include <QHash>
#include <QObject>
#include <QTimer>

#include <cstdint>
#include <memory>
#include <optional>
#include <shared_mutex>

class QImage;
class QJsonObject;

namespace chatterino {

class BadgeElement;
enum class MessagePlatform : std::uint8_t;
struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

namespace chatbadges {

std::uint64_t revision();
void notifyChanged();
pajlada::Signals::Signal<> &changed();
QString tooltip(const BadgeElement &badge, QString text,
                const QString &channelName, MessagePlatform platform);
float muggyBadgeSizeMultiplier();
QImage readCustomBadgeImage(const QString &file);
std::optional<QHash<QString, EmotePtr>> parseStreamNook(const QJsonObject &root);
std::optional<QHash<QString, EmotePtr>> parseLimerino(const QJsonObject &root);
std::optional<QHash<QString, EmotePtr>> parseMuggyRino(const QJsonObject &root);

}  // namespace chatbadges

class CommunityBadges final : public QObject
{
public:
    void initialize();
    EmotePtr streamNookBadge(const QString &userID) const;
    EmotePtr limerinoBadge(const QString &userID) const;
    EmotePtr muggyRinoBadge(const QString &userID) const;

private:
    struct Catalog {
        QHash<QString, EmotePtr> badges;
        QByteArray payload;
        QByteArray etag;
        bool loading = false;
    };
    using ParseCatalog = std::optional<QHash<QString, EmotePtr>> (*)(
        const QJsonObject &);

    void refreshLocalBadge();
    void refreshCatalogs();
    void loadCatalog(Catalog &catalog, const char *url, ParseCatalog parse);

    mutable std::shared_mutex mutex_;
    Catalog streamNook_;
    Catalog limerino_;
    Catalog muggyRino_;
    QString localUserID_;
    EmotePtr localBadge_;
    QTimer refreshTimer_;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
