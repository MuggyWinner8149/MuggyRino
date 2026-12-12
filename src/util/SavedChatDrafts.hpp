// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QString>
#include <QStringView>

namespace chatterino {

inline constexpr qsizetype SAVED_CHAT_DRAFT_LIMIT = 4096;

bool isSavableChatDraft(QStringView text);

// An empty result means there is no saved draft for this destination.
ExpectedStr<QString> loadSavedChatDraft(const QString &profileDirectory,
                                        QStringView destinationKey);

// An empty replacement removes the saved copy. Compare against the copy the
// caller saw so an open menu cannot overwrite or remove a newer draft.
ExpectedStr<void> replaceSavedChatDraft(const QString &profileDirectory,
                                        QStringView destinationKey,
                                        QStringView expected,
                                        QStringView replacement);

}  // namespace chatterino
