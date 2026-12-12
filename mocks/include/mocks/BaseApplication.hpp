#pragma once

#include "common/Args.hpp"
#include "controllers/twitch/LiveController.hpp"
#include "mocks/DisabledStreamerMode.hpp"
#include "mocks/EmptyApplication.hpp"
#include "mocks/TwitchUsers.hpp"
#include "providers/bttv/BttvLiveUpdates.hpp"
#include "providers/twitch/PubSubManager.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"

#include <QString>

#include <memory>
#include <optional>
#include <vector>

namespace chatterino::mock {

/**
 * BaseApplication intends to be a mock application with a few more sane defaults, but with less configurability
 */
class BaseApplication : public EmptyApplication
{
public:
    BaseApplication()
        : settings(this->modes_, this->args, this->settingsDir.path(),
                   {.isTest = true})
        , updates(this->paths_, this->settings)
        , theme(this->paths_)
        , fonts(this->settings)
    {
    }

    explicit BaseApplication(const QString &settingsData)
        : EmptyApplication(settingsData)
        , settings(this->modes_, this->args, this->settingsDir.path(),
                   {.isTest = true})
        , updates(this->paths_, this->settings)
        , theme(this->paths_)
        , fonts(this->settings)
    {
    }

    Updates &getUpdates() override
    {
        return this->updates;
    }

    IStreamerMode *getStreamerMode() override
    {
        return &this->streamerMode;
    }

    Theme *getThemes() override
    {
        return &this->theme;
    }

    Fonts *getFonts() override
    {
        return &this->fonts;
    }

    ITwitchUsers *getTwitchUsers() override
    {
        return &this->twitchUsers;
    }

    PubSub *getTwitchPubSub() override
    {
        // Channels connect to the signals even when networking is disabled.
        if (!this->pubSub_)
        {
            this->pubSub_.emplace(QStringLiteral("wss://127.0.0.1:9050"));
        }
        return &*this->pubSub_;
    }

    ITwitchLiveController *getTwitchLiveController() override
    {
        return &this->liveController_;
    }

    BttvLiveUpdates *getBttvLiveUpdates() override
    {
        return nullptr;
    }

    SeventvEventAPI *getSeventvEventAPI() override
    {
        return nullptr;
    }

    Args args;
    Settings settings;
    Updates updates;
    DisabledStreamerMode streamerMode;
    Theme theme;
    Fonts fonts;
    TwitchUsers twitchUsers;

private:
    class LiveController final : public ITwitchLiveController
    {
    public:
        void add(const std::shared_ptr<TwitchChannel> &channel) override
        {
            this->channels.emplace_back(channel);
        }

        std::vector<std::weak_ptr<TwitchChannel>> channels;
    };

    std::optional<PubSub> pubSub_;
    LiveController liveController_;
};

}  // namespace chatterino::mock
