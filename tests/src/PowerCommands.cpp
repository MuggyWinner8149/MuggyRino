// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/PowerCommands.hpp"

#include "Test.hpp"

#include <QTemporaryDir>

using namespace chatterino;

TEST(PowerCommands, PreservesTheOrderAndTemplateAfterEdits)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    PowerCommand recipe{
        .id = QStringLiteral("2aeb107d-c0e5-4ca2-afca-68aa56335c3d"),
        .name = QStringLiteral("Clip notes"),
        .steps = {PowerCommandStep::SaveWithNote,
                  PowerCommandStep::CopyFormatted,
                  PowerCommandStep::JumpToLive},
        .noteTemplate = QStringLiteral("Try this later · {channel}"),
        .copyTemplate = QStringLiteral("[{time}] {channel}: {message}"),
    };
    ASSERT_TRUE(editPowerCommand(profile.path(), std::nullopt, recipe));
    auto changed = recipe;
    std::swap(changed.steps[0], changed.steps[1]);
    ASSERT_TRUE(editPowerCommand(profile.path(), recipe, changed));
    EXPECT_FALSE(editPowerCommand(profile.path(), recipe, std::nullopt));
    const auto saved = loadPowerCommands(profile.path());
    ASSERT_TRUE(saved);
    ASSERT_EQ(saved->size(), 1U);
    EXPECT_EQ(saved->front(), changed);

    ASSERT_TRUE(editPowerCommand(profile.path(), changed, std::nullopt));
    const auto remaining = loadPowerCommands(profile.path());
    ASSERT_TRUE(remaining);
    EXPECT_TRUE(remaining->empty());
}

TEST(PowerCommands, RejectsDuplicateAndInvalidStepsWithoutWriting)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    PowerCommand recipe{
        .id = QStringLiteral("2aeb107d-c0e5-4ca2-afca-68aa56335c3d"),
        .name = QStringLiteral("Return live"),
        .steps = {PowerCommandStep::JumpToLive},
    };
    ASSERT_TRUE(editPowerCommand(profile.path(), std::nullopt, recipe));
    auto duplicate = recipe;
    duplicate.id = QStringLiteral("2aeb107d-c0e5-4ca2-afca-68aa56335c3e");
    duplicate.name = QStringLiteral("RETURN LIVE");
    EXPECT_FALSE(editPowerCommand(profile.path(), std::nullopt, duplicate));
    auto invalid = recipe;
    invalid.steps.push_back(PowerCommandStep::JumpToLive);
    EXPECT_FALSE(editPowerCommand(profile.path(), recipe, invalid));
    const auto saved = loadPowerCommands(profile.path());
    ASSERT_TRUE(saved);
    ASSERT_EQ(saved->size(), 1U);
    EXPECT_EQ(saved->front(), recipe);
}
