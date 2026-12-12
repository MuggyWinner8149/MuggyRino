// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/SavedMessages.hpp"
#include "util/ChatterLabels.hpp"

#include <QDialog>
#include <QHash>
#include <pajlada/signals/signalholder.hpp>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

namespace chatterino {

class SavedMessagesDialog final : public QDialog
{
public:
    static void showFor(QWidget *parent);
    static void showForTwitchAuthor(QWidget *parent, const QString &author);

    SavedMessagesDialog(const QString &profileDirectory,
                        const QString &logDirectory, QWidget *parent,
                        const QString &selectedKey = {},
                        const QString &twitchAuthor = {});

    void reject() override;

private:
    const SavedMessage *selectedMessage() const;
    void reload(const QString &selectedKey = {});
    void filterEntries(const QString &selectedKey = {});
    void showSelection();
    void noteChanged();
    void saveNote();
    void removeSelected();
    void openLocalHistory();

    const QString profileDirectory_;
    const QString logDirectory_;
    const QString twitchAuthor_;
    std::vector<SavedMessage> entries_;
    ChatterLabels labels_;
    pajlada::Signals::SignalHolder labelConnections_;
    QHash<QString, QString> drafts_;
    bool loaded_ = false;

    QLineEdit *search_{};
    QListWidget *list_{};
    QLabel *details_{};
    QPlainTextEdit *message_{};
    QPlainTextEdit *note_{};
    QLabel *status_{};
    QPushButton *saveNote_{};
    QPushButton *copy_{};
    QPushButton *history_{};
    QPushButton *remove_{};
};

}  // namespace chatterino
