#pragma once

#include <QColor>
#include <QString>

namespace chatterino {

struct SettingsTheme {
    QColor background;
    QColor surface;
    QColor raisedSurface;
    QColor text;
    QColor mutedText;
    QColor disabledText;
    QColor border;
    QColor accent;
    QColor selectionSurface;
};

inline const SettingsTheme &settingsTheme()
{
    static const SettingsTheme value{
        .background = QColor(QStringLiteral("#171a1f")),
        .surface = QColor(QStringLiteral("#20242b")),
        .raisedSurface = QColor(QStringLiteral("#2c323c")),
        .text = QColor(QStringLiteral("#f1f3f6")),
        .mutedText = QColor(QStringLiteral("#b8c0cd")),
        .disabledText = QColor(QStringLiteral("#8994a4")),
        .border = QColor(QStringLiteral("#687487")),
        .accent = QColor(QStringLiteral("#9ccaff")),
        .selectionSurface = QColor(QStringLiteral("#283d55")),
    };
    return value;
}

inline constexpr int minimumSettingsTextSize = 11;
inline constexpr int maximumSettingsTextSize = 16;

}
