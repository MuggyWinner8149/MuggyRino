#pragma once

#include "providers/chatterino/ChatterinoBadges.hpp"

#include <unordered_map>

namespace chatterino::mock {

class ChatterinoBadges : public IChatterinoBadges
{
public:
    std::optional<EmotePtr> getBadge(const UserId &id) override
    {
        auto it = this->users.find(id);
        if (it != this->users.end())
        {
            return it->second;
        }
        return std::nullopt;
    }

    EmotePtr getKickBadge(uint64_t kickID) override
    {
        const auto channel = this->kickToTwitch.find(kickID);
        if (channel == this->kickToTwitch.end())
        {
            return {};
        }
        return this->getBadge(channel->second).value_or(nullptr);
    }

    void setKickMapping(const QString &twitchID, uint64_t kickID) override
    {
        this->kickToTwitch.insert_or_assign(kickID, UserId{twitchID});
    }

    void setBadge(UserId id, EmotePtr emote)
    {
        this->users.emplace(std::move(id), std::move(emote));
    }

private:
    std::unordered_map<UserId, EmotePtr> users;
    std::unordered_map<uint64_t, UserId> kickToTwitch;
};

}  // namespace chatterino::mock
