// SPDX-FileCopyrightText: 2025 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "EditUserNotesDialog.hpp"

#include "Application.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Theme.hpp"
#include "widgets/helper/CmdDeleteKeyFilter.hpp"
#include "widgets/layout/FlowLayout.hpp"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QKeySequence>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {
namespace {

class NotesPreview final : public QTextBrowser
{
public:
    using QTextBrowser::QTextBrowser;

protected:
    QVariant loadResource(int, const QUrl &) override
    {
        // Preview note text without fetching images or opening local files.
        return {};
    }
};

void finishEdit(QTextEdit &editor, const QTextCursor &cursor)
{
    editor.setTextCursor(cursor);
    editor.setFocus();
}

void toggleLinePrefix(QTextEdit &editor, const QString &prefix)
{
    auto cursor = editor.textCursor();
    const bool hadSelection = cursor.hasSelection();
    const int selectionStart = cursor.selectionStart();
    const int selectionEnd = cursor.selectionEnd();
    const int firstLine = editor.document()->findBlock(selectionStart).position();
    const auto lastBlock = editor.document()->findBlock(
        std::max(selectionStart, selectionEnd - 1));

    cursor.setPosition(firstLine);
    cursor.setPosition(lastBlock.position() + lastBlock.length() - 1,
                       QTextCursor::KeepAnchor);
    auto lines = cursor.selectedText().split(QChar::ParagraphSeparator);
    const bool removePrefix = std::ranges::all_of(lines, [&](const auto &line) {
        return line.startsWith(prefix);
    });
    for (auto &line : lines)
    {
        if (removePrefix)
        {
            line.remove(0, prefix.size());
        }
        else if (!line.startsWith(prefix))
        {
            line.prepend(prefix);
        }
    }
    cursor.insertText(lines.join(u'\n'));
    if (hadSelection)
    {
        cursor.setPosition(firstLine, QTextCursor::KeepAnchor);
    }
    else
    {
        const int offset = selectionStart - firstLine;
        const int prefixSize = static_cast<int>(prefix.size());
        cursor.setPosition(
            firstLine + (removePrefix ? std::max(0, offset - prefixSize)
                                      : offset + prefixSize));
    }
    finishEdit(editor, cursor);
}

void toggleInlineMarker(QTextEdit &editor, const QString &marker)
{
    auto cursor = editor.textCursor();
    const int start = cursor.selectionStart();
    const int markerSize = static_cast<int>(marker.size());
    if (!cursor.hasSelection())
    {
        cursor.insertText(marker + marker);
        cursor.setPosition(start + markerSize);
        finishEdit(editor, cursor);
        return;
    }

    auto selection = cursor.selectedText();
    if (selection.endsWith(QChar::ParagraphSeparator))
    {
        selection.chop(1);
        cursor.setPosition(start);
        cursor.setPosition(start + static_cast<int>(selection.size()),
                           QTextCursor::KeepAnchor);
    }
    const int end = cursor.selectionEnd();
    int contentStart = start;
    if (selection.size() > 2 * markerSize && selection.startsWith(marker) &&
        selection.endsWith(marker))
    {
        selection = selection.mid(markerSize, selection.size() - 2 * markerSize);
        cursor.insertText(selection.replace(QChar::ParagraphSeparator, u'\n'));
    }
    else
    {
        auto surrounding = cursor;
        bool alreadyWrapped = false;
        if (start >= markerSize &&
            end + markerSize < editor.document()->characterCount())
        {
            surrounding.setPosition(start - markerSize);
            surrounding.setPosition(end + markerSize, QTextCursor::KeepAnchor);
            const auto wrapped = surrounding.selectedText();
            alreadyWrapped = wrapped.startsWith(marker) &&
                             wrapped.endsWith(marker);
        }

        selection.replace(QChar::ParagraphSeparator, u'\n');
        if (alreadyWrapped)
        {
            cursor = surrounding;
            cursor.insertText(selection);
            contentStart -= markerSize;
        }
        else
        {
            cursor.insertText(marker + selection + marker);
            contentStart += markerSize;
        }
    }

    cursor.setPosition(contentStart);
    cursor.setPosition(contentStart + static_cast<int>(selection.size()),
                       QTextCursor::KeepAnchor);
    finishEdit(editor, cursor);
}

void insertMarkdownLink(QTextEdit &editor)
{
    auto cursor = editor.textCursor();
    auto label = cursor.selectedText();
    if (label.endsWith(QChar::ParagraphSeparator))
    {
        label.chop(1);
        const int start = cursor.selectionStart();
        cursor.setPosition(start);
        cursor.setPosition(start + static_cast<int>(label.size()),
                           QTextCursor::KeepAnchor);
    }
    label.replace(QChar::ParagraphSeparator, u'\n');

    constexpr QStringView urlPlaceholder(u"https://");
    const bool needsLabel = label.isEmpty();
    if (needsLabel)
    {
        label = QStringLiteral("link text");
    }
    const int start = cursor.selectionStart();
    cursor.insertText(QStringLiteral("[%1](%2)").arg(label, urlPlaceholder));
    const int selectionLength =
        static_cast<int>(needsLabel ? label.size() : urlPlaceholder.size());
    const int selectionStart =
        needsLabel ? start + 1 : cursor.position() - 1 - selectionLength;
    cursor.setPosition(selectionStart);
    cursor.setPosition(selectionStart + selectionLength,
                       QTextCursor::KeepAnchor);
    finishEdit(editor, cursor);
}

}  // namespace

EditUserNotesDialog::EditUserNotesDialog(QWidget *parent)
    : BasePopup(
          {
              BaseWindow::EnableCustomFrame,
              BaseWindow::DisableLayoutSave,
              BaseWindow::BoundsCheckOnShow,
          },
          parent)
{
    this->resize(700, 450);
    this->setMinimumSize(360, 300);

    auto *container = this->getLayoutContainer();
    auto *layout = new QVBoxLayout(container);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto *toolbar = new FlowLayout(FlowLayout::Options{0, 5, 5});
    layout->addLayout(toolbar);

    this->splitter_ = new QSplitter(Qt::Horizontal, container);
    this->splitter_->setChildrenCollapsible(false);
    this->textEdit_ = new QTextEdit(this->splitter_);
    this->textEdit_->setAcceptRichText(false);
    this->textEdit_->setAccessibleName("Notes");
    this->textEdit_->setPlaceholderText("Write a note…");
    this->textEdit_->document()->setDocumentMargin(10);
    this->textEdit_->installEventFilter(new CmdDeleteKeyFilter(this->textEdit_));

    this->preview_ = new NotesPreview(this->splitter_);
    this->preview_->setOpenLinks(false);
    this->preview_->setAccessibleName("Markdown preview");
    this->preview_->document()->setDocumentMargin(10);
    this->preview_->hide();
    layout->addWidget(this->splitter_, 1);

    const auto addTool = [&](const QString &label, const QString &tooltip) {
        auto *tool = new QToolButton(container);
        tool->setText(label);
        tool->setToolTip(tooltip);
        tool->setFocusPolicy(Qt::StrongFocus);
        toolbar->addWidget(tool);
        return tool;
    };

    const auto addPrefixTool = [&](const QString &label, const QString &tooltip,
                                   const QString &prefix) {
        QObject::connect(addTool(label, tooltip), &QToolButton::clicked, this,
                         [this, prefix] {
                             toggleLinePrefix(*this->textEdit_, prefix);
                         });
    };
    const auto addInlineTool = [&](const QString &label, const QString &tooltip,
                                   const QString &marker) {
        QObject::connect(addTool(label, tooltip), &QToolButton::clicked, this,
                         [this, marker] {
                             toggleInlineMarker(*this->textEdit_, marker);
                         });
    };

    addPrefixTool("Heading", "Toggle a heading on the selected lines", "### ");
    addInlineTool("Bold", "Toggle bold on the selection", "**");
    addInlineTool("Italic", "Toggle italics on the selection", "*");
    addPrefixTool("Quote", "Toggle a quote on the selected lines", "> ");
    QObject::connect(addTool("Link", "Insert a Markdown link"),
                     &QToolButton::clicked, this, [this] {
                         insertMarkdownLink(*this->textEdit_);
                     });
    addPrefixTool("List", "Toggle bullets on the selected lines", "- ");

    const auto shortcutLabel = [](QKeySequence::StandardKey key) {
        return QKeySequence(key).toString(QKeySequence::NativeText);
    };
    auto *undo = addTool("Undo", QStringLiteral("Undo (%1)").arg(
                                    shortcutLabel(QKeySequence::Undo)));
    auto *redo = addTool("Redo", QStringLiteral("Redo (%1)").arg(
                                    shortcutLabel(QKeySequence::Redo)));
    undo->setEnabled(false);
    redo->setEnabled(false);
    QObject::connect(undo, &QToolButton::clicked, this->textEdit_,
                     &QTextEdit::undo);
    QObject::connect(redo, &QToolButton::clicked, this->textEdit_,
                     &QTextEdit::redo);
    QObject::connect(this->textEdit_, &QTextEdit::undoAvailable, undo,
                     &QToolButton::setEnabled);
    QObject::connect(this->textEdit_, &QTextEdit::redoAvailable, redo,
                     &QToolButton::setEnabled);

    this->previewCheckBox_ = new QCheckBox("Markdown preview", container);
    toolbar->addWidget(this->previewCheckBox_);
    QObject::connect(this->previewCheckBox_, &QCheckBox::toggled, this,
                     [this](bool checked) {
                         this->preview_->setVisible(checked);
                         if (checked)
                         {
                             this->updatePreview();
                             this->splitter_->setSizes({1, 1});
                         }
                     });

    auto *actions = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, container);
    auto *save = actions->button(QDialogButtonBox::Save);
    save->setText("Save notes");
    save->setToolTip(QStringLiteral("Save notes (%1)").arg(
        shortcutLabel(QKeySequence::Save)));
    layout->addWidget(actions);
    QObject::connect(actions, &QDialogButtonBox::accepted, this, [this] {
        this->onOk.invoke(this->textEdit_->toPlainText());
        this->close();
    });
    QObject::connect(actions, &QDialogButtonBox::rejected, this, [this] {
        this->close();
    });
    auto *saveShortcut = new QShortcut(QKeySequence::Save, this);
    QObject::connect(saveShortcut, &QShortcut::activated, save,
                     &QPushButton::click);

    QObject::connect(this->textEdit_, &QTextEdit::textChanged, this, [this] {
        if (this->previewCheckBox_->isChecked())
        {
            this->updatePreview();
        }
    });
    QObject::connect(this->preview_, &QTextBrowser::anchorClicked, this,
                     [](QUrl url) {
                         if (url.scheme().isEmpty())
                         {
                             if (url.path().isEmpty())
                             {
                                 return;
                             }
                             url = QUrl(QStringLiteral("https://") +
                                        url.toString());
                         }
                         const auto scheme = url.scheme().toLower();
                         if (url.isValid() &&
                             (scheme == u"http" || scheme == u"https" ||
                              scheme == u"ftp" || scheme == u"file" ||
                              scheme == u"mailto"))
                         {
                             QDesktopServices::openUrl(url);
                         }
                     });

    this->themeChangedEvent();
}

void EditUserNotesDialog::setNotes(const QString &notes)
{
    this->textEdit_->setPlainText(notes);
}

void EditUserNotesDialog::updateWindowTitle(const QString &displayUsername)
{
    this->setWindowTitle("Editing notes for " + displayUsername);
}

void EditUserNotesDialog::showEvent(QShowEvent *event)
{
    this->textEdit_->setFocus(Qt::FocusReason::ActiveWindowFocusReason);
    BasePopup::showEvent(event);
}

void EditUserNotesDialog::themeChangedEvent()
{
    BasePopup::themeChangedEvent();
    if (!this->preview_)
    {
        return;
    }

    auto palette = this->palette();
    palette.setColor(QPalette::Window,
                     this->theme->tabs.selected.backgrounds.regular);
    palette.setColor(QPalette::WindowText, this->theme->window.text);
    palette.setColor(QPalette::Base, this->theme->splits.background);
    palette.setColor(QPalette::Text, this->theme->window.text);
    palette.setColor(QPalette::ButtonText, this->theme->window.text);
    palette.setColor(QPalette::Link, this->theme->accent);
    this->setPalette(palette);

    this->refreshControlSizes();
}

void EditUserNotesDialog::scaleChangedEvent(float scale)
{
    BasePopup::scaleChangedEvent(scale);
    if (this->preview_)
    {
        this->refreshControlSizes();
    }
}

void EditUserNotesDialog::refreshControlSizes()
{
    const auto scale = this->scale();
    auto font = getApp()->getFonts()->getFont(FontStyle::UiMedium, scale);
    if (this->theme->customization.interfaceFontSize <= 0)
    {
        font.setPointSizeF(12.0 * scale);
    }
    auto *container = this->getLayoutContainer();
    container->setFont(font);
    for (auto *button : container->findChildren<QAbstractButton *>())
    {
        button->setMinimumHeight(qRound(34 * scale));
    }

    this->textEdit_->document()->setDefaultFont(font);
    this->preview_->document()->setDefaultFont(font);
}

void EditUserNotesDialog::updatePreview()
{
    const auto text = this->textEdit_->toPlainText();
    auto *scrollbar = this->preview_->verticalScrollBar();
    const int previousScroll = scrollbar->value();
    this->preview_->setMarkdown(
        text.isEmpty() ? QStringLiteral("*Your formatted note appears here.*")
                       : text);
    scrollbar->setValue(previousScroll);
}

}
