// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/signalholder.hpp>
#include <QObject>
#include <QTimer>

namespace chatterino {

constexpr long unsigned GIF_FRAME_LENGTH = 20;

class GIFTimer : public QObject
{
public:
    void initialize();

    bool shouldAnimate() const;
    long unsigned position()
    {
        return this->position_;
    }

    void registerOpenOverlayWindow();
    void unregisterOpenOverlayWindow();

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void queueSurfaceRefresh();
    void refreshTimer();

    QTimer timer;
    pajlada::Signals::SignalHolder settingsConnections_;
    long unsigned position_{};
    size_t openOverlayWindows_ = 0;
    bool hasAnimationSurfaces_ = false;
    bool surfaceRefreshQueued_ = false;
};

}  // namespace chatterino
