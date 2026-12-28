// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include <array>
#include <vector>

namespace chatterino {

class Theme;

enum class SetupPackKind { Scene, Theme, Command };

struct SetupPackItem {
    SetupPackKind kind;
    QString name;
    QJsonObject payload;
    int omitted = 0;
};

struct SetupPackContents {
    std::vector<SetupPackItem> items;
    QStringList issues;
};

struct SetupPackCatalog : SetupPackContents {
    std::array<QStringList, 3> names;
    std::array<bool, 3> unavailable{};
};

struct SetupPackDestination {
    QString name;
    QString unavailableReason;

    bool operator==(const SetupPackDestination &) const = default;
};

struct ImportedChatWindow {
    QString label;
    QJsonArray tabs;
};

struct ImportedChatTabs {
    std::vector<ImportedChatWindow> windows;
    qsizetype skippedTabs = 0;
    bool skippedPanes = false;
};

ExpectedStr<ImportedChatTabs> readForkChatTabs(const QString &sourcePath);
ExpectedStr<QJsonObject> forkChatSelection(QJsonArray tabs);

QString setupPackKindLabel(SetupPackKind kind);
QString setupPackItemSummary(const SetupPackItem &item);
SetupPackCatalog loadSetupPackCatalog(const QString &directory,
                                      const Theme &theme);
ExpectedStr<SetupPackContents> readSetupPack(const QString &path);
ExpectedStr<void> writeSetupPack(const QString &path,
                                 const std::vector<SetupPackItem> &items);
std::vector<SetupPackDestination> planSetupPackImport(
    const SetupPackCatalog &catalog, const std::vector<SetupPackItem> &items);
ExpectedStr<void> importSetupPackItem(const QString &directory, Theme &theme,
                                      const SetupPackItem &item,
                                      const QString &destination);

}  // namespace chatterino
