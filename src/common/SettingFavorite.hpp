// SPDX-License-Identifier: MIT

#pragma once

#include "util/RapidjsonHelpers.hpp"
#include "util/RapidJsonSerializeQString.hpp"

#include <QString>

namespace chatterino {

struct SettingFavorite {
    QString title;
    QString section;

    bool operator==(const SettingFavorite &) const = default;
};

}  // namespace chatterino

namespace pajlada {

template <>
struct Serialize<chatterino::SettingFavorite> {
    static rapidjson::Value get(const chatterino::SettingFavorite &value,
                                rapidjson::Document::AllocatorType &allocator)
    {
        rapidjson::Value object(rapidjson::kObjectType);
        chatterino::rj::set(object, "title", value.title, allocator);
        chatterino::rj::set(object, "section", value.section, allocator);
        return object;
    }
};

template <>
struct Deserialize<chatterino::SettingFavorite> {
    static chatterino::SettingFavorite get(const rapidjson::Value &value,
                                            bool *error = nullptr)
    {
        chatterino::SettingFavorite result;
        if (value.IsObject())
        {
            chatterino::rj::getSafe(value, "title", result.title);
            chatterino::rj::getSafe(value, "section", result.section);
        }
        if (result.title.isEmpty() || result.section.isEmpty() ||
            result.title.size() > 256 || result.section.size() > 96)
        {
            PAJLADA_REPORT_ERROR(error);
            return {};
        }
        return result;
    }
};

}  // namespace pajlada
