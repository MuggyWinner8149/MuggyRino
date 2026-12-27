// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QObject>

class QWidget;

namespace chatterino {

class WindowVisibility : public QObject
{
    Q_OBJECT

public:
    static WindowVisibility *get();
    static bool isShown(const QWidget *widget);
    static bool canDraw(const QWidget *widget);

Q_SIGNALS:
    void changed();

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit WindowVisibility(QObject *parent);
    void scheduleChanged();

    bool changeQueued_ = false;
};

}  // namespace chatterino
