// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/EditUserNotesDialog.hpp"
#include "widgets/dialogs/ModeratorCommentsView.hpp"

#include "mocks/BaseApplication.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QToolButton>

#include <algorithm>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

template <typename Button>
Button *findButton(const QWidget &parent, const QString &text)
{
    const auto buttons = parent.findChildren<Button *>();
    const auto button = std::ranges::find_if(buttons, [&](const auto *item) {
        return item->text() == text;
    });
    return button == buttons.end() ? nullptr : *button;
}

QRect boundsIn(const QWidget *widget, const QWidget &ancestor)
{
    return {widget->mapTo(&ancestor, QPoint{}), widget->size()};
}

TEST(EditUserNotesDialog, ReadableControlsFitAndKeepWorkingAtNarrowWidth)
{
    mock::BaseApplication application;
    EditUserNotesDialog dialog;
    dialog.setNotes(u"First line\nSecond line"_s);
    dialog.show();
    dialog.resize(440, 360);
    QApplication::processEvents();
    ASSERT_EQ(dialog.width(), 440);

    auto *preview = dialog.findChild<QTextBrowser *>();
    ASSERT_NE(preview, nullptr);
    auto editors = dialog.findChildren<QTextEdit *>();
    editors.removeAll(preview);
    ASSERT_EQ(editors.size(), 1);
    auto *editor = editors.front();

    QRect editorBounds = boundsIn(editor, dialog);
    for (const auto &label :
         {u"Heading"_s, u"Bold"_s, u"Italic"_s, u"Quote"_s, u"Link"_s,
          u"List"_s, u"Undo"_s, u"Redo"_s})
    {
        const auto *tool = findButton<QToolButton>(dialog, label);
        ASSERT_NE(tool, nullptr);
        EXPECT_GE(tool->height(), 30);
        EXPECT_TRUE(dialog.rect().contains(boundsIn(tool, dialog)));
        EXPECT_LT(boundsIn(tool, dialog).bottom(), editorBounds.top());
    }

    editor->selectAll();
    findButton<QToolButton>(dialog, u"List"_s)->click();
    EXPECT_EQ(editor->toPlainText(), u"- First line\n- Second line"_s);
    auto *undo = findButton<QToolButton>(dialog, u"Undo"_s);
    auto *redo = findButton<QToolButton>(dialog, u"Redo"_s);
    ASSERT_TRUE(undo->isEnabled());
    undo->click();
    EXPECT_EQ(editor->toPlainText(), u"First line\nSecond line"_s);
    ASSERT_TRUE(redo->isEnabled());
    redo->click();
    EXPECT_EQ(editor->toPlainText(), u"- First line\n- Second line"_s);

    editor->setPlainText(u"Ada writes this.\n"_s);
    auto cursor = editor->textCursor();
    cursor.setPosition(4);
    cursor.setPosition(10, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    auto *bold = findButton<QToolButton>(dialog, u"Bold"_s);
    bold->click();
    EXPECT_EQ(editor->toPlainText(), u"Ada **writes** this.\n"_s);
    bold->click();
    EXPECT_EQ(editor->toPlainText(), u"Ada writes this.\n"_s);

    auto *previewToggle =
        findButton<QCheckBox>(dialog, u"Markdown preview"_s);
    ASSERT_NE(previewToggle, nullptr);
    EXPECT_LT(boundsIn(previewToggle, dialog).bottom(), editorBounds.top());
    previewToggle->click();
    dialog.setNotes(u"# Note title\n\n"_s +
                    u"A longer note.\n\n"_s.repeated(70));
    QApplication::processEvents();
    EXPECT_TRUE(preview->isVisible());
    EXPECT_TRUE(preview->toPlainText().startsWith(u"Note title"));
    EXPECT_GT(preview->verticalScrollBar()->maximum(), 0);
    EXPECT_LT(boundsIn(editor, dialog).right(), boundsIn(preview, dialog).left());

    QString saved;
    auto connection = dialog.onOk.connect([&](const QString &text) {
        saved = text;
    });
    auto *save = findButton<QPushButton>(dialog, u"Save notes"_s);
    ASSERT_NE(save, nullptr);
    EXPECT_GE(save->height(), 30);
    EXPECT_TRUE(dialog.rect().contains(boundsIn(save, dialog)));
    save->click();
    EXPECT_EQ(saved, editor->toPlainText());
}

TEST(ModeratorCommentsView, NarrowSignedOutViewKeepsLoginActionReadable)
{
    mock::BaseApplication application;
    ModeratorCommentsView comments;
    comments.refreshStyle(1.F);
    comments.resize(400, 275);
    comments.setContext(u"123"_s, u"fixture_room"_s, u"456"_s,
                        u"fixture_user"_s, false, true);
    comments.activate();
    comments.show();
    QApplication::processEvents();

    auto *openSettings = findButton<QPushButton>(comments, u"Open settings"_s);
    auto *add = findButton<QPushButton>(comments, u"Add comment"_s);
    auto *input = comments.findChild<QLineEdit *>();
    ASSERT_NE(openSettings, nullptr);
    ASSERT_NE(add, nullptr);
    ASSERT_NE(input, nullptr);
    EXPECT_TRUE(openSettings->isVisible());
    EXPECT_TRUE(openSettings->isEnabled());
    EXPECT_FALSE(input->isEnabled());
    EXPECT_FALSE(add->isEnabled());
    for (auto *control : {static_cast<QWidget *>(openSettings),
                          static_cast<QWidget *>(add),
                          static_cast<QWidget *>(input)})
    {
        EXPECT_GE(control->height(), 30);
        EXPECT_GE(control->font().pointSizeF(), 12.0);
        EXPECT_TRUE(comments.rect().contains(boundsIn(control, comments)));
    }

    const auto labels = comments.findChildren<QLabel *>();
    const auto status = std::ranges::find_if(labels, [](const auto *label) {
        return label->text().contains(u"moderator account");
    });
    ASSERT_NE(status, labels.end());
    EXPECT_TRUE((*status)->wordWrap());
    EXPECT_TRUE(comments.rect().contains(boundsIn(*status, comments)));
    EXPECT_GE((*status)->height(), (*status)->fontMetrics().lineSpacing());
    if (QGuiApplication::platformName() != u"minimal")
    {
        // The minimal plugin cannot load the bundled font and reports
        // synthetic wrapping metrics. Check actual text fit with real fonts.
        EXPECT_GE((*status)->height(),
                  (*status)->heightForWidth((*status)->width()));
    }
    EXPECT_LT(boundsIn(*status, comments).right(),
              boundsIn(openSettings, comments).left());
    EXPECT_LT(boundsIn(input, comments).right(), boundsIn(add, comments).left());
}

}  // namespace
}  // namespace chatterino
