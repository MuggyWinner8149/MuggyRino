// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/SavedMessages.hpp"

#include <QStringList>

#include <optional>

class QWidget;

namespace chatterino {

// Nearby public messages are supplied in display order on either side of the
// original. Twitch actions require the original author's Twitch user ID.
void showRoomReviewQueue(QWidget *parent,
                         std::optional<SavedMessage> message = std::nullopt,
                         QStringList before = {}, QStringList after = {},
                         QString twitchUserId = {});

}  // namespace chatterino
