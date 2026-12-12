// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/helper/GifTimer.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QApplication>
#include <QEvent>
#include <QWidget>

#include <algorithm>

namespace chatterino {

void GIFTimer::initialize()
{
    this->timer.setInterval(GIF_FRAME_LENGTH);
    this->timer.setTimerType(Qt::PreciseTimer);

    const auto settingsChanged = [this] {
        this->refreshTimer();
    };
    getSettings()->animateEmotes.connect(settingsChanged,
                                         this->settingsConnections_, false);
    getSettings()->animationsWhenFocused.connect(
        settingsChanged, this->settingsConnections_, false);

    QObject::connect(qApp, &QGuiApplication::applicationStateChanged, this,
                     [this] {
                         this->queueSurfaceRefresh();
                     });
    QObject::connect(qApp, &QApplication::focusChanged, this, [this] {
        if (getSettings()->animationsWhenFocused)
        {
            this->queueSurfaceRefresh();
        }
    });
    qApp->installEventFilter(this);

    QObject::connect(&this->timer, &QTimer::timeout, this, [this] {
        if (!this->shouldAnimate())
        {
            return;
        }

        this->position_ += GIF_FRAME_LENGTH;
        if (auto *app = tryGetApp())
        {
            if (Image::takeStreamingGifRepaint(this->position_))
            {
                app->getWindows()->repaintTwitchGifs();
            }
            app->getWindows()->repaintGifEmotes();
        }
    });

    this->refreshTimer();
}

void GIFTimer::registerOpenOverlayWindow()
{
    this->openOverlayWindows_++;
    this->queueSurfaceRefresh();
}

void GIFTimer::unregisterOpenOverlayWindow()
{
    assert(this->openOverlayWindows_ >= 1);
    this->openOverlayWindows_--;
    this->queueSurfaceRefresh();
}

bool GIFTimer::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type())
    {
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::WindowStateChange: {
            auto *widget = qobject_cast<QWidget *>(watched);
            if (widget && widget->isWindow())
            {
                this->queueSurfaceRefresh();
            }
            break;
        }
        default:
            break;
    }
    return false;
}

void GIFTimer::queueSurfaceRefresh()
{
    if (this->surfaceRefreshQueued_)
    {
        return;
    }
    this->surfaceRefreshQueued_ = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            this->surfaceRefreshQueued_ = false;
            this->refreshTimer();
        },
        Qt::QueuedConnection);
}

void GIFTimer::refreshTimer()
{
    const auto appState = QGuiApplication::applicationState();
    this->hasAnimationSurfaces_ =
        appState != Qt::ApplicationHidden &&
        appState != Qt::ApplicationSuspended &&
        std::ranges::any_of(
            QApplication::topLevelWidgets(), [](const QWidget *widget) {
                return widget->isVisible() && !widget->isMinimized();
            });
    const bool animate = this->shouldAnimate();
    if (animate == this->timer.isActive())
    {
        return;
    }
    if (animate)
    {
        this->timer.start();
    }
    else
    {
        this->timer.stop();
    }
    if (this->hasAnimationSurfaces_)
    {
        if (auto *app = tryGetApp())
        {
            app->getWindows()->repaintTwitchGifs();
        }
    }
}

bool GIFTimer::shouldAnimate() const
{
    if (!this->hasAnimationSurfaces_ || !getSettings()->animateEmotes)
    {
        return false;
    }

    return !getSettings()->animationsWhenFocused ||
           this->openOverlayWindows_ != 0 ||
           QApplication::activeWindow() != nullptr;
}

}  // namespace chatterino
