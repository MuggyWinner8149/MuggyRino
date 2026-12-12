// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UsercardAppearance.hpp"

#include "mocks/BaseApplication.hpp"
#include "Test.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QPushButton>
#include <QSpinBox>

using namespace chatterino;

TEST(UsercardAppearanceTest, LoadsOnlyBoundedSizesAndValidColors)
{
    EXPECT_EQ(UsercardAppearance::fromJson(QStringLiteral("invalid")),
              UsercardAppearance{});
    const auto appearance = UsercardAppearance::fromJson(QStringLiteral(R"({
            "family":"Sans Serif",
            "usernameSize":105,
            "detailSize":3,
            "detailColor":"#3e5f80",
            "followingColor":"transparent"
        })"));
    EXPECT_EQ(appearance.usernameSize, 30);
    EXPECT_EQ(appearance.detailSize, 8);
    EXPECT_EQ(appearance.detailColor, QColor("#3e5f80"));
    EXPECT_FALSE(appearance.followingColor.isValid());
    EXPECT_EQ(UsercardAppearance::fromJson(appearance.toJson()), appearance);
}

TEST(UsercardAppearanceTest, ScalesCardFontsAndKeepsContrast)
{
    const UsercardAppearance appearance;
    const QFont base(QStringLiteral("Sans Serif"), 9, QFont::Bold);
    const auto name =
        usercardFont(appearance, base, appearance.usernameSize, 1.25F);
    EXPECT_GT(name.pointSizeF(), base.pointSizeF());
    EXPECT_DOUBLE_EQ(name.pointSizeF(), 21.25);
    EXPECT_EQ(UsercardAppearance::fromJson(QStringLiteral("{}")), appearance);
    EXPECT_EQ(UsercardAppearance::fromJson(QStringLiteral(R"({"detailSize":0})"))
                  .detailSize,
              0);
    EXPECT_DOUBLE_EQ(
        usercardFont(appearance, base, appearance.detailSize, 1.25F).pointSizeF(),
        15);
    EXPECT_EQ(usercardFont(appearance, base, 0, 1.25F), base);

    const QColor dark("#202020");
    const QColor light("#f0f0f0");
    EXPECT_EQ(usercardTextColor(QColor("#292929"), light, dark), light);
    EXPECT_EQ(usercardTextColor(QColor("#e0e0e0"), dark, light), dark);
    EXPECT_EQ(usercardTextColor(QColor("#9ddcff"), light, dark),
              QColor("#9ddcff"));
}

TEST(UsercardAppearanceTest, PreviewCanResetAndCancelAtNarrowWidths)
{
    mock::BaseApplication application;
    QWidget card;
    std::optional<UsercardAppearance> preview;
    auto *dialog = openUsercardAppearanceEditor(
        &card, [&preview](std::optional<UsercardAppearance> value) {
            preview = std::move(value);
        });
    ASSERT_NE(dialog, nullptr);
    ASSERT_TRUE(preview.has_value());
    EXPECT_EQ(preview->usernameSize, UsercardAppearance{}.usernameSize);

    auto *size = dialog->findChild<QSpinBox *>();
    ASSERT_NE(size, nullptr);
    size->setValue(25);
    EXPECT_EQ(preview->usernameSize, 25);

    auto *reset = dialog->findChild<QPushButton *>(
        QStringLiteral("UsercardAppearanceReset"));
    ASSERT_NE(reset, nullptr);
    dialog->resize(400, dialog->height());
    QCoreApplication::processEvents();
    EXPECT_LE(dialog->width(), 400);
    EXPECT_TRUE(dialog->rect().contains(
        QRect(reset->mapTo(dialog, QPoint{}), reset->size())));
    reset->click();
    EXPECT_EQ(*preview, UsercardAppearance{});

    dialog->reject();
    EXPECT_FALSE(preview.has_value());
}
