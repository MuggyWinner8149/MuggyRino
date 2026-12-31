// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "common/ChatAppearance.hpp"
#include "util/AskMuggy.hpp"
#include "util/SavedMessages.hpp"

#include <QPointer>
#include <QUuid>

class QDialog;
class QWidget;

namespace chatterino {

class Split;
class Window;

namespace askmuggy {

struct ChatRow {
    QPointer<Split> split;
    SavedMessage message;
    bool first = false;
    bool mention = false;
};

enum class ChatScope { CurrentSplit, OpenSplits, SinceBookmark };
QList<ChatRow> chatRows(Window *window, Split *split, ChatScope scope);
QJsonArray publicContext(const QList<ChatRow> &rows);
bool jumpToRow(const ChatRow &row);
int filterMatches(const Action &action, const QList<ChatRow> &rows);
QJsonObject workspaceLayout(const Action &action);

struct Applied {
    QPointer<Split> split;
    QPointer<Window> scene;
    QByteArray sceneFingerprint;
    QString room;
    std::optional<ChatAppearance> appearanceBefore;
    std::optional<ChatAppearance> appearanceAfter;
    QList<QUuid> filtersBefore;
    QList<QUuid> filtersAfter;
    QUuid addedFilter;
    QString addedFilterExpression;
    QString addedFilterName;
    QString draft;
    QList<QPointer<QDialog>> dialogs;
};

bool needsSplit(ActionKind kind);
QString roomId(Split *split);

ExpectedStr<Applied> apply(Window *window, Split *split, QWidget *parent,
                           const Plan &plan);
ExpectedStr<void> undo(const Applied &applied);

}  // namespace askmuggy
}  // namespace chatterino
