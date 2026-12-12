// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/MessageFlag.hpp"

#include <memory>
#include <optional>

class QWidget;

namespace chatterino {
class Split;
struct Message;

void showChatCatchUp(Split *split);
void showGroupCatchUp(QWidget *parent);
void showPersonalInbox(QWidget *parent);

// Called only for new messages in open splits after their filters run.
void observePersonalInbox(Split *split,
                          const std::shared_ptr<const Message> &message,
                          std::optional<MessageFlags> overridingFlags);
}  // namespace chatterino
