// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>
#include <QStringView>

#include <optional>

namespace chatterino {

enum class OpenChannelPlatform {
    Twitch,
    Kick,
    YouTube,
    TikTok,
};

struct OpenChannelTarget {
    OpenChannelPlatform platform;
    QString source;
};

// Recognizes provider URLs without opening them or doing a lookup.
std::optional<OpenChannelTarget> parseOpenChannelLink(QStringView input);

}  // namespace chatterino
