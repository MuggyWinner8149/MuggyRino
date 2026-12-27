// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/WindowVisibility.hpp"

#ifdef Q_OS_MACOS
#    include "util/MacOsHelpers.h"
#endif

#include <QApplication>
#include <QEvent>
#include <QWidget>
#include <QWindow>

namespace chatterino {
namespace {

QEvent::Type occlusionEvent()
{
    static const auto type =
        static_cast<QEvent::Type>(QEvent::registerEventType());
    return type;
}

}  // namespace

WindowVisibility *WindowVisibility::get()
{
    static auto *monitor = new WindowVisibility(qApp);
    return monitor;
}

WindowVisibility::WindowVisibility(QObject *parent)
    : QObject(parent)
{
    qApp->installEventFilter(this);
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == QStringLiteral("cocoa"))
    {
        watchMacWindowOcclusion(this, occlusionEvent());
    }
#endif
}

bool WindowVisibility::isShown(const QWidget *widget)
{
    if (!widget || !widget->isVisible() || widget->window()->isMinimized())
    {
        return false;
    }
    const auto state = QGuiApplication::applicationState();
    return state != Qt::ApplicationHidden && state != Qt::ApplicationSuspended;
}

bool WindowVisibility::canDraw(const QWidget *widget)
{
    if (!isShown(widget))
    {
        return false;
    }

#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == QStringLiteral("cocoa"))
    {
        return !isMacWindowOccluded(*widget->window());
    }
#else
    const auto *window = widget->window()->windowHandle();
    const auto platform = QGuiApplication::platformName();
    if (window && (platform == QStringLiteral("windows") ||
                   platform == QStringLiteral("xcb") ||
                   platform.startsWith(QStringLiteral("wayland"))))
    {
        return window->isExposed();
    }
#endif
    return true;
}

bool WindowVisibility::event(QEvent *event)
{
    if (event->type() == occlusionEvent())
    {
        this->scheduleChanged();
        return true;
    }
    return QObject::event(event);
}

bool WindowVisibility::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Expose && qobject_cast<QWindow *>(watched))
    {
        this->scheduleChanged();
    }
    return false;
}

void WindowVisibility::scheduleChanged()
{
    if (this->changeQueued_)
    {
        return;
    }
    this->changeQueued_ = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            this->changeQueued_ = false;
            Q_EMIT this->changed();
        },
        Qt::QueuedConnection);
}

}  // namespace chatterino
