// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QColor>
#include <QFont>
#include <QString>

#include <functional>
#include <optional>

class QDialog;
class QWidget;

namespace pajlada::Signals {
class SignalHolder;
}

namespace chatterino {

struct UsercardAppearance {
    QString family;
    int usernameSize = 17;
    // Zero uses the current theme's interface size.
    int detailSize = 12;
    int avatarSize = 100;
    int badgeSize = 100;
    bool boldName = true;
    QColor usernameColor;
    QColor detailColor;
    QColor followingColor;
    QColor subscriberColor;
    QColor accentColor;

    bool operator==(const UsercardAppearance &) const = default;

    static UsercardAppearance fromJson(const QString &data);
    QString toJson() const;
};

UsercardAppearance getUsercardAppearance(const QString &profile = {});
void connectUsercardAppearanceChanges(pajlada::Signals::SignalHolder &holder,
                                      std::function<void()> callback);

QFont usercardFont(const UsercardAppearance &appearance, QFont base,
                   int pointSize, float scale);
QColor usercardTextColor(const QColor &choice, const QColor &themeText,
                         const QColor &background);

QDialog *openUsercardAppearanceEditor(
    QWidget *card,
    std::function<void(std::optional<UsercardAppearance>)> preview,
    const QString &profile = {});

}  // namespace chatterino
