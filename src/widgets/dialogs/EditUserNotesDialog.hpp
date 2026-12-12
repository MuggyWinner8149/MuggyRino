// SPDX-FileCopyrightText: 2025 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "pajlada/signals/signal.hpp"
#include "widgets/BasePopup.hpp"

class QCheckBox;
class QSplitter;
class QTextBrowser;
class QTextEdit;

namespace chatterino {

class EditUserNotesDialog : public BasePopup
{
    Q_OBJECT

public:
    EditUserNotesDialog(QWidget *parent = nullptr);

    void setNotes(const QString &initialNotes);
    void updateWindowTitle(const QString &displayUsername);

    pajlada::Signals::Signal<const QString &> onOk;

protected:
    void showEvent(QShowEvent *event) override;
    void themeChangedEvent() override;
    void scaleChangedEvent(float scale) override;

private:
    void refreshControlSizes();
    void updatePreview();

    QTextEdit *textEdit_{};
    QCheckBox *previewCheckBox_{};
    QSplitter *splitter_{};
    QTextBrowser *preview_{};
};

}
