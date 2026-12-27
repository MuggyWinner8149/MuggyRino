// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QDialog>

namespace chatterino {

class AppImageSetupDialog final : public QDialog
{
public:
    AppImageSetupDialog(const QString &image, const QString &dataDirectory,
                        QWidget *parent = nullptr);
};

void showAppImageSetup(QWidget *parent);

}  // namespace chatterino
