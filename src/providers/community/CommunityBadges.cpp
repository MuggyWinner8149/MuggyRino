// SPDX-License-Identifier: MIT

#include "providers/community/CommunityBadges.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/Message.hpp"
#include "messages/MessageElement.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "util/PostToThread.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPixmap>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>

namespace chatterino {
namespace {

constexpr qsizetype MAX_CATALOG_BYTES = 2 * 1024 * 1024;
std::atomic_uint64_t badgeRevision{1};

bool validUserID(const QString &id)
{
    return !id.isEmpty() && id.size() <= 20 &&
           std::ranges::all_of(id, [](QChar ch) { return ch >= u'0' && ch <= u'9'; });
}

bool streamNookImage(const QString &value)
{
    const QUrl url(value, QUrl::StrictMode);
    return value.size() <= 2048 && url.isValid() && url.scheme() == "https" &&
           url.userInfo().isEmpty() && url.port(-1) == -1 && !url.hasFragment() &&
           (url.host() == "streamnook.app" || url.host() == "cdn.streamnook.app");
}

EmotePtr muggyBadge(const QImage &image, const QString &id,
                   const QString &label, const QString &detail)
{
    if (image.isNull())
    {
        return {};
    }
    const QSize canvasSize(72, 72);
    const auto artSize = image.size().scaled(canvasSize, Qt::KeepAspectRatio)
                             .expandedTo(QSize(1, 1));
    QPixmap pixmap(canvasSize);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRect(QPoint((72 - artSize.width()) / 2,
                                       (72 - artSize.height()) / 2), artSize),
                          image);
    }
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{"muggyrino:" + id},
        .images = ImageSet{Image::fromResourcePixmap(pixmap, 0.25)},
        .tooltip = Tooltip{label.toHtmlEscaped() + "<br>" + detail.toHtmlEscaped()},
    });
}

}  // namespace

namespace chatbadges {

std::uint64_t revision()
{
    return badgeRevision.load(std::memory_order_relaxed);
}

pajlada::Signals::Signal<> &changed()
{
    static pajlada::Signals::Signal<> signal;
    return signal;
}

void notifyChanged()
{
    badgeRevision.fetch_add(1, std::memory_order_relaxed);
    if (QCoreApplication::instance() == nullptr)
    {
        return;
    }
    runInGuiThread([] {
        static bool pending = false;
        if (pending || dynamic_cast<Application *>(tryGetApp()) == nullptr ||
            isAppAboutToQuit())
        {
            return;
        }
        pending = true;
        QTimer::singleShot(250, QCoreApplication::instance(), [] {
            pending = false;
            if (auto *app = dynamic_cast<Application *>(tryGetApp());
                app && !isAppAboutToQuit())
            {
                app->getWindows()->forceLayoutChannelViews();
                changed().invoke();
            }
        });
    });
}

QString tooltip(const BadgeElement &badge, QString text,
                const QString &channelName, MessagePlatform platform)
{
    using Flag = MessageElementFlag;
    if (const auto set = badge.twitchBadgeSetID())
    {
        const auto version = badge.twitchBadgeVersion().value_or(QString{});
        text += QString("<br><small>Twitch · %1%2</small>")
                    .arg(set->toHtmlEscaped(),
                         version.isEmpty() ? QString{}
                                           : " / " + version.toHtmlEscaped());
        if (!channelName.isEmpty() && badge.getFlags().hasAny(
                {Flag::BadgeChannelAuthority, Flag::BadgeSubscription}))
        {
            text += "<br><small>#" + channelName.toHtmlEscaped() + "</small>";
        }
        if (dynamic_cast<const ModBadgeElement *>(&badge) ||
            dynamic_cast<const VipBadgeElement *>(&badge))
        {
            text += "<br><small>Artwork from FrankerFaceZ</small>";
        }
        return text;
    }

    constexpr std::pair<Flag, const char *> sources[] = {
        {Flag::BadgeChatterino, "Chatterino"}, {Flag::BadgeFfz, "FrankerFaceZ"},
        {Flag::BadgeFfzAp, "FFZ:AP"}, {Flag::BadgeBttv, "BetterTTV"},
        {Flag::BadgeSevenTV, "7TV"}, {Flag::BadgeHomiesSupporter, "Chatterino Homies"},
        {Flag::BadgeHomiesCustom, "Chatterino Homies"},
        {Flag::BadgeMoltorino, "Moltorino"}, {Flag::BadgeBluzyrino, "Bluzyrino"},
        {Flag::BadgeJilChat, "JilChat"}, {Flag::BadgeWydios, "Wydios"},
        {Flag::BadgeBadgeHQ, "BadgeHQ"}, {Flag::BadgeStreamNook, "StreamNook"},
        {Flag::BadgeMuggyRino, "MuggyRino"}, {Flag::BadgeSharedChannel, "Twitch Shared Chat"},
    };
    for (const auto &[flag, source] : sources)
    {
        if (badge.getFlags().has(flag))
        {
            return text + "<br><small>From " + QString::fromLatin1(source) + "</small>";
        }
    }
    switch (platform)
    {
        case MessagePlatform::Kick:
            return text + "<br><small>From Kick</small>";
        case MessagePlatform::YouTube:
            return text + "<br><small>From YouTube</small>";
        case MessagePlatform::TikTok:
            return text + "<br><small>From TikTok</small>";
        default:
            return text + "<br><small>From Twitch</small>";
    }
}

float muggyBadgeSizeMultiplier()
{
    const auto size = getSettings()->muggyBadgeScale.getValue();
    return std::isfinite(size) ? std::clamp(size, 0.5F, 2.F) : 1.F;
}

QImage readCustomBadgeImage(const QString &file)
{
    const QFileInfo info(file);
    if (!info.isAbsolute() || !info.isFile() || info.size() > 8 * 1024 * 1024)
    {
        return {};
    }
    QImageReader reader(file);
    const auto format = reader.format();
    const auto size = reader.size();
    if ((format != "png" && format != "jpeg" && format != "webp") ||
        !size.isValid() || size.width() > 4096 || size.height() > 4096)
    {
        return {};
    }
    reader.setAutoTransform(true);
    reader.setScaledSize(size.scaled(72, 72, Qt::KeepAspectRatio)
                             .expandedTo(QSize(1, 1)));
    return reader.read();
}

std::optional<QHash<QString, EmotePtr>> parseStreamNook(const QJsonObject &root)
{
    const auto catalog = root.value("badges");
    if (!catalog.isArray() || catalog.toArray().size() > 256)
    {
        return std::nullopt;
    }

    QHash<QString, EmotePtr> badges;
    qsizetype assignments = 0;
    for (const auto &entry : catalog.toArray())
    {
        const auto row = entry.toObject();
        const auto id = row.value("version").toString();
        const auto name = row.value("name").toString();
        const auto image = row.value("image_url").toString();
        const auto applied = row.value("active_userids");
        if (id.isEmpty() || id.size() > 80 || name.isEmpty() || name.size() > 160 ||
            !streamNookImage(image) || !applied.isArray())
        {
            continue;
        }
        const auto description = row.value("description").toString().left(300);
        auto emote = std::make_shared<const Emote>(Emote{
            .name = EmoteName{"streamnook:" + id},
            .images = ImageSet{Image::fromUrl(Url{image}, 1.0, QSize(18, 18))},
            .tooltip = Tooltip{name.toHtmlEscaped() +
                (description.isEmpty() ? QString{} : "<br>" + description.toHtmlEscaped())},
        });
        for (const auto &value : applied.toArray())
        {
            if (++assignments > 50000)
            {
                return std::nullopt;
            }
            const auto userID = value.toString();
            if (validUserID(userID) && !badges.contains(userID))
            {
                badges.insert(userID, emote);
            }
        }
    }
    if (!catalog.toArray().isEmpty() && badges.isEmpty() &&
        root.value("entitlements").toInt() > 0)
    {
        return std::nullopt;
    }
    return badges;
}

}  // namespace chatbadges

void CommunityBadges::initialize()
{
    QHash<QString, EmotePtr> projectBadges;
    QFile manifest(":/muggyrino-badges.json");
    if (manifest.open(QIODevice::ReadOnly))
    {
        const auto root = QJsonDocument::fromJson(manifest.readAll()).object();
        const auto logo = QImage(":/icon.png");
        for (const auto &entry : root.value("badges").toArray())
        {
            const auto row = entry.toObject();
            auto emote = muggyBadge(logo, row.value("id").toString(),
                                    row.value("name").toString(),
                                    row.value("description").toString());
            for (const auto &user : row.value("active_userids").toArray())
            {
                if (emote && validUserID(user.toString()))
                {
                    projectBadges.insert(user.toString(), emote);
                }
            }
        }
    }
    {
        std::unique_lock lock(this->mutex_);
        this->muggyRinoBadges_ = std::move(projectBadges);
    }

    auto &settings = *getSettings();
    const auto reload = [this] { this->refreshLocalBadge(); };
    settings.personalMuggyBadgeUser.connect(reload, this->connections_, false);
    settings.personalMuggyBadgeLabel.connect(reload, this->connections_, false);
    settings.personalMuggyBadgeImage.connect(reload, this->connections_, false);
    settings.useCustomBadgeLayouts.connect(chatbadges::notifyChanged,
                                           this->connections_, false);
    settings.muggyBadgeScale.connect(chatbadges::notifyChanged,
                                    this->connections_, false);
    this->refreshLocalBadge();

    this->streamNookTimer_.setInterval(std::chrono::minutes(10));
    QObject::connect(&this->streamNookTimer_, &QTimer::timeout, this,
                     [this] { this->loadStreamNook(); });
    settings.showBadgesStreamNook.connect([this](bool enabled) {
        if (enabled)
        {
            this->loadStreamNook();
            this->streamNookTimer_.start();
        }
        else
        {
            this->streamNookTimer_.stop();
        }
    }, this->connections_);
}

void CommunityBadges::refreshLocalBadge()
{
    const auto &settings = *getSettings();
    const auto id = settings.personalMuggyBadgeUser.getValue();
    const auto label = settings.personalMuggyBadgeLabel.getValue().trimmed().left(60);
    const auto file = settings.personalMuggyBadgeImage.getValue();
    EmotePtr local;
    if (validUserID(id) && (!label.isEmpty() || !file.isEmpty()))
    {
        auto image = chatbadges::readCustomBadgeImage(file);
        if (image.isNull())
        {
            image = QImage(":/icon.png");
        }
        local = muggyBadge(image, "personal", label.isEmpty() ? QString("MuggyRino") : label,
                           "Personal badge on this device");
    }
    {
        std::unique_lock lock(this->mutex_);
        this->localUserID_ = id;
        this->localBadge_ = std::move(local);
    }
    chatbadges::notifyChanged();
}

void CommunityBadges::loadStreamNook()
{
    if (this->streamNookLoading_ || !getSettings()->showBadgesStreamNook)
    {
        return;
    }
    this->streamNookLoading_ = true;
    NetworkRequest("https://streamnook.app/api/v1/cosmetics/badges/users")
        .header("Accept", "application/json")
        .maximumResponseSize(MAX_CATALOG_BYTES)
        .timeout(8000)
        .caller(this)
        .onSuccess([this](const NetworkResult &result) {
            const auto payload = result.getData();
            if (payload == this->streamNookPayload_)
            {
                return;
            }
            if (auto badges = chatbadges::parseStreamNook(result.parseJson()))
            {
                this->streamNookPayload_ = payload;
                {
                    std::unique_lock lock(this->mutex_);
                    this->streamNookBadges_ = std::move(*badges);
                }
                chatbadges::notifyChanged();
            }
        })
        .finally([this] { this->streamNookLoading_ = false; })
        .execute();
}

EmotePtr CommunityBadges::streamNookBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    return this->streamNookBadges_.value(userID);
}

EmotePtr CommunityBadges::muggyRinoBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    return this->localBadge_ && userID == this->localUserID_
               ? this->localBadge_ : this->muggyRinoBadges_.value(userID);
}

}  // namespace chatterino
