// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/RapidjsonHelpers.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>

namespace chatterino {

inline constexpr int DEFAULT_CHAT_ICON_SIZE = 100;

enum class ChatAppearanceScope { Everywhere, Channel, Split };

inline bool isChatIconSize(int value)
{
    return value == 80 || value == 100 || value == 120;
}

struct ChatAppearance {
    // Zero inherits the app's current value, including changes made later.
    int textSize{};
    int lineSpacing{};
    int badgeSize{};
    int stillEmotes{};
    int backgroundDimming{};
    int iconSize{};
    int timestampSize{};

    bool operator==(const ChatAppearance &) const = default;

    ChatAppearance normalized() const
    {
        const auto choice = [](int value, std::initializer_list<int> options) {
            return std::ranges::find(options, value) == options.end() ? 0
                                                                     : value;
        };
        return {
            .textSize = choice(this->textSize, {85, 100, 115, 130, 150}),
            .lineSpacing = choice(this->lineSpacing, {2, 4, 6}),
            .badgeSize = choice(this->badgeSize, {75, 100, 125, 150}),
            .stillEmotes = choice(this->stillEmotes, {1}),
            .backgroundDimming =
                choice(this->backgroundDimming, {25, 50, 75, 100}),
            .iconSize = isChatIconSize(this->iconSize) ? this->iconSize : 0,
            .timestampSize =
                choice(this->timestampSize, {85, 100, 115, 130, 150}),
        };
    }

    void overlay(const ChatAppearance &overrides)
    {
        constexpr std::array fields{
            &ChatAppearance::textSize, &ChatAppearance::lineSpacing,
            &ChatAppearance::badgeSize, &ChatAppearance::stillEmotes,
            &ChatAppearance::backgroundDimming, &ChatAppearance::iconSize,
            &ChatAppearance::timestampSize};
        for (const auto field : fields)
        {
            if (overrides.*field != 0)
            {
                this->*field = overrides.*field;
            }
        }
    }
};

}  // namespace chatterino

namespace pajlada {

template <>
struct Serialize<chatterino::ChatAppearance> {
    static rapidjson::Value get(const chatterino::ChatAppearance &value,
                                rapidjson::Document::AllocatorType &allocator)
    {
        rapidjson::Value result(rapidjson::kObjectType);
        chatterino::rj::set(result, "textSize", value.textSize, allocator);
        chatterino::rj::set(result, "lineSpacing", value.lineSpacing, allocator);
        chatterino::rj::set(result, "badgeSize", value.badgeSize, allocator);
        chatterino::rj::set(result, "stillEmotes", value.stillEmotes, allocator);
        chatterino::rj::set(result, "backgroundDimming", value.backgroundDimming,
                            allocator);
        chatterino::rj::set(result, "iconSize", value.iconSize, allocator);
        chatterino::rj::set(result, "timestampSize", value.timestampSize,
                            allocator);
        return result;
    }
};

template <>
struct Deserialize<chatterino::ChatAppearance> {
    static chatterino::ChatAppearance get(const rapidjson::Value &value,
                                          bool *error = nullptr)
    {
        if (!value.IsObject())
        {
            PAJLADA_REPORT_ERROR(error);
            return {};
        }

        chatterino::ChatAppearance result;
        chatterino::rj::getSafe(value, "textSize", result.textSize);
        chatterino::rj::getSafe(value, "lineSpacing", result.lineSpacing);
        chatterino::rj::getSafe(value, "badgeSize", result.badgeSize);
        chatterino::rj::getSafe(value, "stillEmotes", result.stillEmotes);
        chatterino::rj::getSafe(value, "backgroundDimming",
                                result.backgroundDimming);
        chatterino::rj::getSafe(value, "iconSize", result.iconSize);
        chatterino::rj::getSafe(value, "timestampSize", result.timestampSize);
        return result.normalized();
    }
};

}  // namespace pajlada
