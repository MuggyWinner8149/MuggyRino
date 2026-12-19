// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <pajlada/signals/signal.hpp>
#include <QDateTime>
#include <QString>

#include <vector>
#include <optional>

namespace chatterino {

struct SavedMessage {
    QString key;
    QString messageId;
    QString platform;
    QString channel;
    QString author;
    QString text;
    QString note;
    QDateTime sentAt;
    QString featuredIn;
};

ExpectedStr<std::vector<SavedMessage>> loadSavedMessages(
    const QString &profileDirectory);
ExpectedStr<SavedMessage> saveChatMessage(const QString &profileDirectory,
                                          SavedMessage message);
ExpectedStr<void> setSavedMessageNote(const QString &profileDirectory,
                                      const QString &key, const QString &note);
ExpectedStr<void> removeSavedMessage(const QString &profileDirectory,
                                     const QString &key);

std::optional<SavedMessage> featuredChatMessage(const QString &profileDirectory,
                                               const QString &chat);
ExpectedStr<void> featureChatMessage(const QString &profileDirectory,
                                    const QString &chat, SavedMessage message);
ExpectedStr<void> unfeatureChatMessage(const QString &profileDirectory,
                                      const QString &chat,
                                      const QString &expectedKey);
pajlada::Signals::Signal<const QString &> &featuredChatMessageChanged();

}  // namespace chatterino
