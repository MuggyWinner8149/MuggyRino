// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "common/ChatAppearance.hpp"
#include "util/SavedMessages.hpp"

#include <pajlada/signals/signal.hpp>
#include <QKeySequence>
#include <QString>

class QWidget;

namespace chatterino {

class Split;

enum class RoomRole { Default, Viewer, Vip, Moderator };

struct RoomPreset {
    RoomRole role = RoomRole::Default;
    ChatAppearance appearance;
    bool quietHighlights = false;
    QKeySequence shortcut;
};

RoomPreset roomPresetFor(const QString &key);
pajlada::Signals::Signal<QString> &roomPresetChanged();
void updateRoomPresetShortcut(Split &split, const RoomPreset &preset);
void showRoomPreset(Split *split);
void showRoomReplies(Split *split);
void showRoomHandoff(QWidget *parent, const SavedMessage &message);

}  // namespace chatterino
