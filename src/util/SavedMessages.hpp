// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QDateTime>
#include <QString>

#include <vector>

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
};

ExpectedStr<std::vector<SavedMessage>> loadSavedMessages(
    const QString &profileDirectory);
ExpectedStr<SavedMessage> saveChatMessage(const QString &profileDirectory,
                                          SavedMessage message);
ExpectedStr<void> setSavedMessageNote(const QString &profileDirectory,
                                      const QString &key, const QString &note);
ExpectedStr<void> removeSavedMessage(const QString &profileDirectory,
                                     const QString &key);

}  // namespace chatterino
