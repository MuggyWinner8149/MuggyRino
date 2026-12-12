// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/PowerCommands.hpp"

#include "common/Literals.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>
#include <array>

namespace chatterino {
namespace {

using namespace literals;

constexpr qsizetype MAX_BYTES = 512 * 1024;
constexpr auto STEPS =
    std::to_array<std::pair<QLatin1StringView, PowerCommandStep>>({
        {"save-note"_L1, PowerCommandStep::SaveWithNote},
        {"copy-format"_L1, PowerCommandStep::CopyFormatted},
        {"jump-live"_L1, PowerCommandStep::JumpToLive},
        {"reading-view"_L1, PowerCommandStep::ToggleReadingView},
        {"saved-messages"_L1, PowerCommandStep::OpenSavedMessages},
    });

bool containsStep(const PowerCommand &command, PowerCommandStep step)
{
    return std::ranges::find(command.steps, step) != command.steps.end();
}

QString storePath(const QString &directory)
{
    const QFileInfo info(directory);
    return !directory.isEmpty() && info.isDir() && !info.isSymLink()
               ? QDir(directory).filePath(u"power-commands.json"_s)
               : QString{};
}

bool validCommand(const PowerCommand &command)
{
    const QUuid uuid(command.id);
    if (uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != command.id ||
        command.name.trimmed().isEmpty() || command.name.size() > 80 ||
        command.steps.empty() || command.steps.size() > STEPS.size() ||
        command.noteTemplate.size() > 1024 ||
        command.copyTemplate.size() > 4096 ||
        (containsStep(command, PowerCommandStep::CopyFormatted) &&
         command.copyTemplate.trimmed().isEmpty()))
    {
        return false;
    }
    auto steps = command.steps;
    std::ranges::sort(steps);
    return std::ranges::adjacent_find(steps) == steps.end() &&
           std::ranges::all_of(steps, [](auto step) {
               return std::ranges::any_of(STEPS, [step](const auto &entry) {
                   return entry.second == step;
               });
           });
}

}  // namespace

std::optional<PowerCommand> decodePowerCommand(const QJsonObject &object)
{
    using namespace literals;
    if (!object.value("id"_L1).isString() ||
        !object.value("name"_L1).isString() ||
        !object.value("steps"_L1).isArray() ||
        !object.value("note"_L1).isString() ||
        !object.value("copy"_L1).isString())
    {
        return {};
    }
    PowerCommand command{
        .id = object.value("id"_L1).toString(),
        .name = object.value("name"_L1).toString(),
        .noteTemplate = object.value("note"_L1).toString(),
        .copyTemplate = object.value("copy"_L1).toString(),
    };
    for (const auto &value : object.value("steps"_L1).toArray())
    {
        const auto it = std::ranges::find_if(STEPS, [&](const auto &step) {
            return value.isString() && step.first == value.toString();
        });
        if (it == STEPS.end())
        {
            return {};
        }
        command.steps.push_back(it->second);
    }
    return validCommand(command) ? std::optional{std::move(command)}
                                 : std::nullopt;
}

QJsonObject encodePowerCommand(const PowerCommand &command)
{
    using namespace literals;
    QJsonArray steps;
    for (const auto step : command.steps)
    {
        const auto it = std::ranges::find_if(STEPS, [step](const auto &pair) {
            return pair.second == step;
        });
        if (it != STEPS.end())
        {
            steps.append(QString(it->first));
        }
    }
    return {{"id"_L1, command.id},
            {"name"_L1, command.name},
            {"steps"_L1, steps},
            {"note"_L1, command.noteTemplate},
            {"copy"_L1, command.copyTemplate}};
}

namespace {

ExpectedStr<std::vector<PowerCommand>> readCommands(const QString &path)
{
    if (path.isEmpty())
    {
        return makeUnexpected(u"The MuggyRino profile is unavailable."_s);
    }
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(u"Commands require a regular profile file."_s);
    }
    if (!info.exists())
    {
        return std::vector<PowerCommand>{};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_BYTES)
    {
        return makeUnexpected(u"Could not read user commands."_s);
    }
    const auto bytes = file.read(MAX_BYTES + 1);
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto values = root.value("commands"_L1);
    if (bytes.size() > MAX_BYTES || file.error() != QFileDevice::NoError ||
        root.value("version"_L1).toInt() != 1 || !values.isArray() ||
        values.toArray().size() > MAX_POWER_COMMANDS)
    {
        return makeUnexpected(u"The user command file is invalid."_s);
    }
    std::vector<PowerCommand> commands;
    for (const auto &value : values.toArray())
    {
        auto command = decodePowerCommand(value.toObject());
        if (!command || std::ranges::any_of(commands, [&](const auto &other) {
                return other.id == command->id ||
                       other.name.compare(command->name, Qt::CaseInsensitive) ==
                           0;
            }))
        {
            return makeUnexpected(
                u"The user command file contains an invalid or duplicate command."_s);
        }
        commands.push_back(std::move(*command));
    }
    return commands;
}

ExpectedStr<void> writeCommands(const QString &path,
                                const std::vector<PowerCommand> &commands)
{
    QJsonArray array;
    for (const auto &command : commands)
    {
        array.append(encodePowerCommand(command));
    }
    const auto bytes =
        QJsonDocument(QJsonObject{{"version"_L1, 1}, {"commands"_L1, array}})
            .toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (bytes.size() > MAX_BYTES || !file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not store the user commands."_s);
    }
    return {};
}

}  // namespace

QString powerStepLabel(PowerCommandStep step)
{
    switch (step)
    {
        case PowerCommandStep::SaveWithNote:
            return u"Save message with a note"_s;
        case PowerCommandStep::CopyFormatted:
            return u"Copy formatted message"_s;
        case PowerCommandStep::JumpToLive:
            return u"Jump to live chat"_s;
        case PowerCommandStep::ToggleReadingView:
            return u"Toggle Reading View"_s;
        case PowerCommandStep::OpenSavedMessages:
            return u"Open Saved Messages"_s;
    }
    return {};
}

ExpectedStr<std::vector<PowerCommand>> loadPowerCommands(
    const QString &directory)
{
    return readCommands(storePath(directory));
}

ExpectedStr<void> editPowerCommand(
    const QString &directory, const std::optional<PowerCommand> &original,
    const std::optional<PowerCommand> &replacement)
{
    const auto path = storePath(directory);
    if (path.isEmpty())
    {
        return makeUnexpected(u"The MuggyRino profile is unavailable."_s);
    }
    QLockFile lock(path + u".lock"_s);
    if (!lock.tryLock(0))
    {
        return makeUnexpected(
            u"The user command store is busy or unwritable."_s);
    }
    auto commands = readCommands(path);
    if (!commands)
    {
        return makeUnexpected(commands.error());
    }
    auto item = commands->end();
    if (original)
    {
        item = std::ranges::find(*commands, original->id, &PowerCommand::id);
        if (item == commands->end() || *item != *original)
        {
            return makeUnexpected(
                u"The command changed in another window. Reopen the palette and try again."_s);
        }
    }
    if (replacement)
    {
        if (!validCommand(*replacement) ||
            (original && original->id != replacement->id))
        {
            return makeUnexpected(
                u"Enter a name, up to five different steps, and a valid template for any copy step."_s);
        }
        if (std::ranges::any_of(*commands, [&](const auto &command) {
                return (&command !=
                        (item == commands->end() ? nullptr : &*item)) &&
                       (command.id == replacement->id ||
                        command.name.compare(replacement->name,
                                             Qt::CaseInsensitive) == 0);
            }))
        {
            return makeUnexpected(u"A command already uses that name."_s);
        }
        if (item == commands->end())
        {
            if (commands->size() >= MAX_POWER_COMMANDS)
            {
                return makeUnexpected(
                    u"The palette holds up to 24 user commands."_s);
            }
            commands->push_back(*replacement);
        }
        else
        {
            *item = *replacement;
        }
    }
    else if (item != commands->end())
    {
        commands->erase(item);
    }
    return writeCommands(path, *commands);
}

}  // namespace chatterino
