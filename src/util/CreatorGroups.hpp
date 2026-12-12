// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/OpenChannelTarget.hpp"
#include "util/Expected.hpp"

#include <array>
#include <functional>
#include <optional>
#include <vector>

class QWidget;

namespace chatterino {

inline constexpr std::array OPEN_CHANNEL_PLATFORMS{
    OpenChannelPlatform::Twitch, OpenChannelPlatform::Kick,
    OpenChannelPlatform::YouTube, OpenChannelPlatform::TikTok};

QString openChannelPlatformLabel(OpenChannelPlatform platform);
std::optional<OpenChannelTarget> normalizeNamedChannelTarget(
    OpenChannelPlatform platform, QString source);

struct CreatorGroupLink {
    OpenChannelTarget target;
    bool anonymous = false;

    bool operator==(const CreatorGroupLink &other) const;
    QString label() const;
};

struct CreatorGroup {
    QString name;
    std::vector<CreatorGroupLink> channels;

    bool operator==(const CreatorGroup &) const = default;
};

ExpectedStr<std::vector<CreatorGroup>> loadCreatorGroups(
    const QString &profileDirectory);

ExpectedStr<void> manageCreatorGroups(QWidget *parent,
                                      const QString &profileDirectory,
                                      bool canSave,
                                      std::function<void()> afterClose);

std::optional<CreatorGroupLink> chooseCreatorGroupChannel(
    QWidget *parent, const QString &profileDirectory,
    const std::optional<CreatorGroupLink> &current, bool canSave);

}  // namespace chatterino
