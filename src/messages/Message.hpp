#pragma once

#include "controllers/highlights/HighlightResult.hpp"
#include "messages/MessageFlag.hpp"
#include "providers/twitch/api/HelixEnums.hpp"
#include "providers/twitch/ChannelPointReward.hpp"
#include "util/DebugCount.hpp"
#include "util/QStringHash.hpp"

#include <QColor>
#include <QTime>

#include <cinttypes>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

class QJsonObject;

namespace chatterino {
class MessageElement;
class MessageThread;
class TwitchBadge;
class ScrollbarHighlight;
namespace automod {
struct ReviewItem;
}

enum class MessagePlatform : uint8_t {
    AnyOrTwitch,
    Kick,
    YouTube,
    TikTok,
};

struct Message;
using MessagePtr = std::shared_ptr<const Message>;
using MessagePtrMut = std::shared_ptr<Message>;
struct Message {
    Message();
    ~Message();

    Message(const Message &) = delete;
    Message &operator=(const Message &) = delete;

    Message(Message &&) = delete;
    Message &operator=(Message &&) = delete;

    mutable MessageFlags flags;
    QTime parseTime;
    QString id;
    QString messageText;

    QString loginName;
    QString displayName;
    QString localizedName;
    QString userID;
    QString timeoutUser;
    QString channelName;
    QColor usernameColor;
    QDateTime serverReceivedTime;

    std::vector<TwitchBadge> twitchBadges;

    std::unique_ptr<const std::vector<TwitchBadge>> sharedChatSourceBadges;

    std::vector<std::pair<QString, QString>> twitchBadgeInfos;

    QStringList externalBadges;

    struct TwitchBadgeBlock {
        size_t begin;
        size_t end;
        std::uint64_t revision;
    };
    std::optional<TwitchBadgeBlock> twitchBadgeBlock;

    std::shared_ptr<QColor> highlightColor;
    std::shared_ptr<const std::vector<HighlightMatch>> highlightMatches;
    std::shared_ptr<const automod::ReviewItem> autoModReview;
    std::shared_ptr<const struct TwitchChatEvent> twitchChatEvent;

    std::shared_ptr<MessageThread> replyThread;
    MessagePtr replyParent;
    std::unique_ptr<const QString> replyTargetLogin;
    MessagePtr translatedFrom;
    enum class ReplyStatus : std::uint8_t {

        NotReplyable,

        Replyable,

        ReplyableWithThread,

        NotReplyableWithThread,

        NotReplyableDueToThread,
    };
    ReplyStatus isReplyable() const;
    enum class ClientDetectionStatus : std::uint8_t {
        Unknown = 0,
        Web,
        Android,
        IOS,
        Abnormal,
    };
    static QString clientDetectionStatusToString(
        ClientDetectionStatus status);
    static ClientDetectionStatus classifyClientNonce(const QString &nonce);

    uint32_t count = 1;

    mutable bool frozen = false;

    MessagePlatform platform = MessagePlatform::AnyOrTwitch;

    std::vector<std::unique_ptr<MessageElement>> elements;
    ClientDetectionStatus clientDetection =
        ClientDetectionStatus::Unknown;

    bool emoteOnly = false;

    ScrollbarHighlight getScrollBarHighlight() const;
    bool isHiddenByClientNonce() const;
    bool usesTwitchGigantifyPresentation() const;

    bool isConnectionMessage() const;
    // parseTime has no date, so this wraps around at midnight
    qint64 msecsSinceParsed() const;

    QString getHeaderText() const;

    std::shared_ptr<ChannelPointReward> reward = nullptr;
    QString sharedChatSourceId;
    uint32_t bits{0};
    HelixAnnouncementColor announcementColor{HelixAnnouncementColor::Primary};

    std::shared_ptr<Message> clone() const;

    QString searchText() const;
    bool searchTextContains(const QString &needle) const;
    void setSearchText(QString text);
    void appendSearchText(const QString &text);
    void setTwitchSearchText(const QString &formattedLogin, QString suffix);

    QJsonObject toJson() const;

    void freeze() const
    {
        this->frozen = true;
    }

private:
    enum class SearchTextFormat : std::uint8_t {
        Literal,
        TwitchLogin,
        TwitchLocalized,
        TwitchCombined,
    };

    QString makeTwitchSearchText(const QString &formattedLogin) const;

    // Twitch chat stores only the extra search terms when its search text
    // can be reproduced exactly from the retained message and author names.
    QString searchText_;
    SearchTextFormat searchTextFormat_ = SearchTextFormat::Literal;
};

}
