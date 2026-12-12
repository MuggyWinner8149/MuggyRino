// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/RoomReviewDialog.hpp"

#include "mocks/BaseApplication.hpp"

#include <gtest/gtest.h>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

class ReviewApplication : public mock::BaseApplication
{
public:
    ReviewApplication()
    {
        this->args_.safeMode = true;
        this->paths_.miscDirectory = this->settingsDir.path();
    }
};

TEST(RoomReviewDialog, SafeModeSavesPrivateCaseWithoutEnablingActions)
{
    ReviewApplication application;
    QWidget parent;
    showRoomReviewQueue(&parent,
                        SavedMessage{.messageId = u"fixture-message"_s,
                                     .platform = u"Twitch"_s,
                                     .channel = u"fixture_room"_s,
                                     .author = u"fixture_author"_s,
                                     .text = u"Original public message"_s},
                        {u"Earlier public message"_s},
                        {u"Later public message"_s}, u"456"_s);

    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    ASSERT_TRUE(dialog->isVisible());
    auto *context = dialog->findChild<QPlainTextEdit *>(u"RoomReviewContext"_s);
    auto *rooms = dialog->findChild<QTreeWidget *>(u"RoomReviewRooms"_s);
    auto *action = dialog->findChild<QPushButton *>(u"RoomReviewAction"_s);
    auto *note = dialog->findChild<QLineEdit *>(u"RoomReviewNote"_s);
    auto *save = dialog->findChild<QPushButton *>(u"RoomReviewSave"_s);
    ASSERT_NE(context, nullptr);
    ASSERT_NE(rooms, nullptr);
    ASSERT_NE(action, nullptr);
    ASSERT_NE(note, nullptr);
    ASSERT_NE(save, nullptr);
    EXPECT_TRUE(context->toPlainText().contains(u"Earlier public message"_s));
    EXPECT_TRUE(context->toPlainText().contains(u"Original public message"_s));
    EXPECT_TRUE(context->toPlainText().contains(u"Later public message"_s));
    ASSERT_EQ(rooms->topLevelItemCount(), 1);
    EXPECT_FALSE(
        rooms->topLevelItem(0)->flags().testFlag(Qt::ItemIsUserCheckable));
    EXPECT_FALSE(action->isEnabled());

    dialog->resize(420, 530);
    QApplication::processEvents();
    EXPECT_LE(dialog->width(), 420);
    EXPECT_TRUE(dialog->rect().contains(
        QRect(save->mapTo(dialog, QPoint{}), save->size())));
    EXPECT_TRUE(dialog->rect().contains(
        QRect(action->mapTo(dialog, QPoint{}), action->size())));

    note->setText(u"Local case note"_s);
    save->click();
    QFile file(application.settingsDir.filePath(u"room-review-queue.json"_s));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_TRUE(file.readAll().contains("Local case note"));
    file.close();

    dialog->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    showRoomReviewQueue(&parent);
    dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    note = dialog->findChild<QLineEdit *>(u"RoomReviewNote"_s);
    ASSERT_NE(note, nullptr);
    EXPECT_EQ(note->text(), u"Local case note"_s);
}

}  // namespace
}  // namespace chatterino
