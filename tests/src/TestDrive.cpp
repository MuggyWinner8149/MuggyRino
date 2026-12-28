// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/TestDriveDialog.hpp"

#include "mocks/BaseApplication.hpp"
#include "Test.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QCoreApplication>
#include <QPushButton>
#include <QSpinBox>
#include <QTextBrowser>

using namespace chatterino;

TEST(TestDrive, SamplesStayLocalUntilTheUserAppliesPreferences)
{
    mock::BaseApplication application;
    QWidget parent;
    application.settings.badgeScale = 1.F;
    application.settings.reverseChatScrolling = false;
    application.settings.hideReplyContext = false;
    application.settings.saveSnapshot();
    application.settings.hideReplyContext = true;
    showTestDrive(&parent);
    auto *dialog = parent.findChild<QDialog *>(QStringLiteral("MuggyRinoTestDrive"));
    ASSERT_NE(dialog, nullptr);
    EXPECT_EQ(dialog->findChildren<QTextBrowser *>().size(), 2);
    const auto controls = dialog->findChildren<QSpinBox *>();
    ASSERT_EQ(controls.size(), 2);
    auto *badge = controls.back();
    EXPECT_EQ(badge->accessibleName(), QStringLiteral("Badge size"));
    badge->setValue(140);
    EXPECT_FLOAT_EQ(application.settings.badgeScale.getValue(), 1.F);
    const auto options = dialog->findChildren<QCheckBox *>();
    ASSERT_EQ(options.size(), 2);
    ASSERT_EQ(options.front()->text(), QStringLiteral("Reverse scrolling"));
    options.front()->setChecked(true);
    EXPECT_FALSE(application.settings.reverseChatScrolling.getValue());

    auto *buttons = dialog->findChild<QDialogButtonBox *>();
    ASSERT_NE(buttons, nullptr);
    QPushButton *apply = nullptr;
    for (auto *button : buttons->buttons())
    {
        if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
        {
            apply = qobject_cast<QPushButton *>(button);
        }
    }
    ASSERT_NE(apply, nullptr);
    dialog->resize(400, dialog->height());
    QCoreApplication::processEvents();
    EXPECT_TRUE(dialog->rect().contains(
        QRect(apply->mapTo(dialog, QPoint{}), apply->size())));
    apply->click();
    EXPECT_FLOAT_EQ(application.settings.badgeScale.getValue(), 1.4F);
    application.settings.restoreSnapshot();
    EXPECT_FLOAT_EQ(application.settings.badgeScale.getValue(), 1.4F);
    EXPECT_TRUE(application.settings.reverseChatScrolling.getValue());
    EXPECT_FALSE(application.settings.hideReplyContext.getValue());
}
