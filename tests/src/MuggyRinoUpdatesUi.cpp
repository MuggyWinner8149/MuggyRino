// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "singletons/MuggyRinoUpdater.hpp"

#include <gtest/gtest.h>
#include <QApplication>
#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>

#include <algorithm>

namespace chatterino {

struct MuggyRinoUpdatesUiFixture {
    static void offer(MuggyRinoUpdater &updater, QUrl download)
    {
        updater.release_ = MuggyRinoRelease{
            .version = {1, 42, 3},
            .releasePage = QUrl(QStringLiteral(
                "https://github.com/example/MuggyRino/releases/tag/v1.42.3")),
            .notes = QStringLiteral("Release note line.\n").repeated(60),
            .downloadUrl = std::move(download),
            .downloadSha256 = {},
        };
        updater.setStatus(MuggyRinoUpdater::Status::Available,
                          QStringLiteral("MuggyRino 1.42.3 is available."));
    }
};

TEST(MuggyRinoUpdatesUi, AvailableUpdateFitsNarrowDialog)
{
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater,
        QUrl(QStringLiteral("https://github.com/example/MuggyRino/releases/"
                            "download/v1.42.3/MuggyRino-macos-universal.dmg")));
    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    dialog->resize(350, dialog->height());
    QApplication::processEvents();
    EXPECT_LE(dialog->width(), 350);

    const auto *notes = dialog->findChild<QPlainTextEdit *>();
    ASSERT_NE(notes, nullptr);
    EXPECT_TRUE(notes->isVisible());
    EXPECT_TRUE(notes->isReadOnly());
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto download = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Download update");
    });
    ASSERT_NE(download, buttons.end());
    EXPECT_TRUE((*download)->isVisible());

    const auto *content = dialog->findChild<QScrollArea *>();
    ASSERT_NE(content, nullptr);
    const auto labels = content->widget()->findChildren<QLabel *>(
        QString{}, Qt::FindDirectChildrenOnly);
    ASSERT_EQ(labels.size(), 3);
    EXPECT_TRUE(labels.front()->text().contains(QStringLiteral("1.42.3")));
    EXPECT_LT(labels.back()->geometry().bottom(), notes->geometry().top());
    EXPECT_LT(content->geometry().bottom(), (*download)->geometry().top());
    EXPECT_TRUE(dialog->rect().contains((*download)->geometry()));

    MuggyRinoUpdatesUiFixture::offer(updater, {});
    EXPECT_EQ((*download)->text(), QStringLiteral("View release"));
}

}  // namespace chatterino
