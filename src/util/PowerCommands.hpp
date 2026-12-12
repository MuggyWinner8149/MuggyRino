// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QJsonObject>
#include <QString>

#include <optional>
#include <vector>

namespace chatterino {

inline constexpr int MAX_POWER_COMMANDS = 24;

enum class PowerCommandStep {
    SaveWithNote,
    CopyFormatted,
    JumpToLive,
    ToggleReadingView,
    OpenSavedMessages
};

struct PowerCommand {
    QString id;
    QString name;
    std::vector<PowerCommandStep> steps;
    QString noteTemplate;
    QString copyTemplate;

    bool operator==(const PowerCommand &) const = default;
};

QString powerStepLabel(PowerCommandStep step);
QJsonObject encodePowerCommand(const PowerCommand &command);
std::optional<PowerCommand> decodePowerCommand(const QJsonObject &encoded);
ExpectedStr<std::vector<PowerCommand>> loadPowerCommands(
    const QString &directory);
ExpectedStr<void> editPowerCommand(
    const QString &directory, const std::optional<PowerCommand> &original,
    const std::optional<PowerCommand> &replacement);

}  // namespace chatterino
