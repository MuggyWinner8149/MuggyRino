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

}  // namespace chatbadges

class CommunityBadges final : public QObject
{
public:
    void initialize();
    EmotePtr streamNookBadge(const QString &userID) const;
    EmotePtr muggyRinoBadge(const QString &userID) const;

private:
    void refreshLocalBadge();
    void loadStreamNook();

    mutable std::shared_mutex mutex_;
    QHash<QString, EmotePtr> streamNookBadges_;
    QHash<QString, EmotePtr> muggyRinoBadges_;
    QString localUserID_;
    EmotePtr localBadge_;
    QByteArray streamNookPayload_;
    bool streamNookLoading_ = false;
    QTimer streamNookTimer_;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino
