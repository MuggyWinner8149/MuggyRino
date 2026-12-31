// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

class QDialog;

namespace chatterino {

class Window;

inline constexpr int MAX_WORKSPACE_SCENES = 24;

void showWorkspaceScenes(Window *window);
void showForkChatImport(Window *window, QDialog *parent);
void undoWorkspaceScene(Window *window);
bool saveWorkspaceBeforeUpdate();
bool hasWorkspaceBeforeUpdate();
void openWorkspaceBeforeUpdate(Window *window);
bool validateWorkspaceSceneLayout(const QJsonObject &layout);
Window *openWorkspaceLayout(Window *window, const QJsonObject &layout);
QByteArray workspaceLayoutFingerprint(Window *window);
bool canCloseWorkspaceLayout(Window *window, const QByteArray &fingerprint);
ExpectedStr<QJsonArray> loadWorkspaceScenes(const QString &directory);
ExpectedStr<void> addWorkspaceScene(const QString &directory, const QString &name,
                                    const QJsonObject &layout);

}  // namespace chatterino
