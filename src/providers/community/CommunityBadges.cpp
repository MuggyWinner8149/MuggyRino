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
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <array>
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

EmotePtr limerinoEmote(const QString &id, const QJsonObject &data)
{
    const auto host = data.value("host").toObject();
    const auto base = "https:" + host.value("url").toString();
    const QUrl url(base, QUrl::StrictMode);
    if (base.size() > 1024 || !url.isValid() || url.host() != "api.limerino.com" ||
        !url.userInfo().isEmpty() || url.port(-1) != -1 ||
        url.hasQuery() || url.hasFragment() ||
        !url.path().startsWith("/v1/badges/art/"))
    {
        return {};
    }

    std::array<ImagePtr, 3> images;
    images.fill(Image::getEmpty());
    const auto files = host.value("files").toArray();
    for (const auto &entry : files)
    {
        const auto file = entry.toObject();
        auto filename = file.value("static_name").toString();
        if (filename.isEmpty())
        {
            filename = file.value("name").toString();
        }
        if (filename.size() != 6 || filename[0] < u'1' || filename[0] > u'3' ||
            !filename.endsWith("x.png"))
        {
            continue;
        }
        const auto factor = filename[0].digitValue();
        auto &image = images[factor - 1];
        if (image->isEmpty())
        {
            image = Image::fromUrl(Url{base + "/" + filename}, 1.0 / factor,
                                   QSize(18, 18) * factor);
        }
    }
    if (images.front()->isEmpty())
    {
        return {};
    }

    auto title = data.value("tooltip").toString().left(160);
    if (title.isEmpty())
    {
        title = data.value("name").toString().left(160);
    }
    if (title.isEmpty())
    {
        return {};
    }
    auto text = title.toHtmlEscaped();
    for (const auto *field : {"about", "how_to_get"})
    {
        const auto detail = data.value(field).toString().left(300);
        if (!detail.isEmpty())
        {
            text += "<br>" + detail.toHtmlEscaped();
        }
    }
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{"limerino:" + id},
        .images = ImageSet{images[0], images[1], images[2]},
        .tooltip = Tooltip{std::move(text)},
    });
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
        {Flag::BadgeLimerino, "Limerino"}, {Flag::BadgeMuggyRino, "MuggyRino"},
        {Flag::BadgeSharedChannel, "Twitch Shared Chat"},
    };
    for (const auto &[flag, source] : sources)
    {
        if (badge.getFlags().has(flag))
        {
            text += "<br><small>From " + QString::fromLatin1(source) + "</small>";
            if (badge.getFlags().hasAny(
                    {Flag::BadgeChatterino, Flag::BadgeMoltorino,
                     Flag::BadgeBluzyrino, Flag::BadgeJilChat, Flag::BadgeWydios,
                     Flag::BadgeStreamNook, Flag::BadgeLimerino}))
            {
                text += "<br><small>Community badge linked to this account</small>";
            }
            return text;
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

std::optional<QHash<QString, EmotePtr>> parseLimerino(const QJsonObject &root)
{
    if (!root.value("badges").isArray() || !root.value("users").isObject())
    {
        return std::nullopt;
    }
    const auto catalog = root.value("badges").toArray();
    const auto users = root.value("users").toObject();
    if (catalog.size() > 512 || users.size() > 50000)
    {
        return std::nullopt;
    }

    QHash<QString, EmotePtr> byID;
    for (const auto &entry : catalog)
    {
        const auto row = entry.toObject();
        const auto id = row.value("id").toString();
        if (row.value("kind").toString() == "BADGE" && !id.isEmpty() &&
            id.size() <= 80)
        {
            if (auto emote = limerinoEmote(id, row.value("data").toObject()))
            {
                byID.insert(id, std::move(emote));
            }
        }
    }
    if (byID.isEmpty() && !users.isEmpty())
    {
        return std::nullopt;
    }

    QHash<QString, EmotePtr> badges;
    for (auto user = users.begin(); user != users.end(); ++user)
    {
        const auto assignments = user.value().toArray();
        if (!validUserID(user.key()) || assignments.isEmpty())
        {
            continue;
        }
        // Limerino lists the equipped badge first, followed by owned badges.
        if (const auto emote = byID.value(assignments.first().toString()))
        {
            badges.insert(user.key(), emote);
        }
    }
    return badges;
}

std::optional<QHash<QString, EmotePtr>> parseMuggyRino(const QJsonObject &root)
{
    const auto catalog = root.value("badges");
    if (root.value("version").toInt() != 1 || !catalog.isArray() ||
        catalog.toArray().size() > 256)
    {
        return std::nullopt;
    }

    const QImage logo(":/icon.png");
    static const QRegularExpression badgeID(QStringLiteral("^[a-z0-9_-]{1,80}$"));
    QHash<QString, EmotePtr> badges;
    qsizetype assignments = 0;
    for (const auto &entry : catalog.toArray())
    {
        const auto row = entry.toObject();
        const auto id = row.value("id").toString();
        const auto name = row.value("name").toString().trimmed();
        const auto applied = row.value("active_userids");
        if (id.size() > 80 || !badgeID.match(id).hasMatch() ||
            name.isEmpty() || name.size() > 80 || !applied.isArray())
        {
            return std::nullopt;
        }
        auto description = row.value("description").toString().left(240);
        if (!description.isEmpty())
        {
            description += " · ";
        }
        const auto emote = muggyBadge(
            logo, id, name, description + "Community badge linked to this account");
        if (!emote || (assignments += applied.toArray().size()) > 50000)
        {
            return std::nullopt;
        }
        for (const auto &value : applied.toArray())
        {
            const auto userID = value.toString();
            if (!validUserID(userID) || badges.contains(userID))
            {
                return std::nullopt;
            }
            badges.insert(userID, emote);
        }
    }
    return badges;
}

}  // namespace chatbadges

void CommunityBadges::initialize()
{
    QFile manifest(":/muggyrino-badges.json");
    if (manifest.open(QIODevice::ReadOnly))
    {
        const auto payload = manifest.read(MAX_CATALOG_BYTES);
        if (auto badges = chatbadges::parseMuggyRino(
                QJsonDocument::fromJson(payload).object()))
        {
            std::unique_lock lock(this->mutex_);
            this->muggyRino_.payload = payload;
            this->muggyRino_.badges = std::move(*badges);
        }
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

    this->refreshTimer_.setInterval(std::chrono::minutes(10));
    const auto refresh = [this] { this->refreshCatalogs(); };
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, this, refresh);
    settings.showBadgesStreamNook.connect(refresh, this->connections_, false);
    settings.showBadgesLimerino.connect(refresh, this->connections_, false);
    settings.showBadgesMuggyRino.connect(refresh, this->connections_, false);
    this->refreshCatalogs();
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

void CommunityBadges::refreshCatalogs()
{
    const auto &settings = *getSettings();
    if (settings.showBadgesStreamNook)
    {
        this->loadCatalog(this->streamNook_,
                          "https://streamnook.app/api/v1/cosmetics/badges/users",
                          chatbadges::parseStreamNook);
    }
    if (settings.showBadgesLimerino)
    {
        this->loadCatalog(this->limerino_,
                          "https://api.limerino.com/v1/badges/all",
                          chatbadges::parseLimerino);
    }
    if (settings.showBadgesMuggyRino)
    {
        this->loadCatalog(this->muggyRino_,
                          "https://raw.githubusercontent.com/MuggyWinner8149/MuggyRino/main/resources/muggyrino-badges.json",
                          chatbadges::parseMuggyRino);
    }
    if (settings.showBadgesStreamNook || settings.showBadgesLimerino ||
        settings.showBadgesMuggyRino)
    {
        if (!this->refreshTimer_.isActive())
        {
            this->refreshTimer_.start();
        }
    }
    else
    {
        this->refreshTimer_.stop();
    }
}

void CommunityBadges::loadCatalog(Catalog &catalog, const char *url,
                                  ParseCatalog parse)
{
    if (catalog.loading)
    {
        return;
    }
    catalog.loading = true;
    auto request = NetworkRequest(QUrl(url))
        .header("Accept", "application/json")
        .maximumResponseSize(MAX_CATALOG_BYTES)
        .timeout(8000)
        .caller(this);
    if (!catalog.etag.isEmpty())
    {
        request = std::move(request).header("If-None-Match", catalog.etag);
    }
    std::move(request)
        .onSuccess([this, &catalog, parse](const NetworkResult &result) {
            if (result.status() == 304)
            {
                return;
            }
            const auto &payload = result.getData();
            if (payload == catalog.payload)
            {
                catalog.etag = result.etag();
                return;
            }
            if (auto badges = parse(result.parseJson()))
            {
                catalog.payload = payload;
                catalog.etag = result.etag();
                {
                    std::unique_lock lock(this->mutex_);
                    catalog.badges = std::move(*badges);
                }
                chatbadges::notifyChanged();
            }
        })
        .finally([&catalog] { catalog.loading = false; })
        .execute();
}

EmotePtr CommunityBadges::streamNookBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    return this->streamNook_.badges.value(userID);
}

EmotePtr CommunityBadges::limerinoBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    return this->limerino_.badges.value(userID);
}

EmotePtr CommunityBadges::muggyRinoBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    return this->localBadge_ && userID == this->localUserID_
               ? this->localBadge_ : this->muggyRino_.badges.value(userID);
}

}  // namespace chatterino
