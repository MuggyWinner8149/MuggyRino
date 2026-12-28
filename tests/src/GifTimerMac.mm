// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "Test.hpp"
#include "util/WindowVisibility.hpp"

#import <AppKit/AppKit.h>
#include <QEventLoop>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>
#include <QWidget>

using namespace chatterino;

namespace {

bool waitFor(const auto &condition)
{
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        QEventLoop loop;
        QTimer::singleShot(100, &loop, &QEventLoop::quit);
        loop.exec();
        if (condition())
        {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST(GifTimerTest, MacCoveredWindowBecomesDrawableAgain)
{
    if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
    {
        GTEST_SKIP() << "Requires the native Cocoa window system";
    }

    const auto center =
        QGuiApplication::primaryScreen()->availableGeometry().center();
    QWidget chat;
    chat.setGeometry(QRect(center - QPoint(110, 90), QSize(220, 180)));
    chat.show();
    chat.raise();
    chat.activateWindow();

    auto *view = (__bridge NSView *)reinterpret_cast<void *>(
        chat.effectiveWinId());
    NSWindow *chatWindow = view.window;
    ASSERT_TRUE(chatWindow != nil);
    const auto appKitSaysVisible = [chatWindow] {
        return (chatWindow.occlusionState & NSWindowOcclusionStateVisible) != 0;
    };
    if (!waitFor(appKitSaysVisible))
    {
        GTEST_SKIP() << "AppKit did not expose the fixture window in this display session";
    }
    ASSERT_TRUE(WindowVisibility::canDraw(&chat));

    // AppKit only occludes a window when an opaque window covers it.
    NSWindow *cover = [[NSWindow alloc]
        initWithContentRect:NSInsetRect(chatWindow.frame, -50, -50)
                  styleMask:NSWindowStyleMaskTitled
                    backing:NSBackingStoreBuffered
                      defer:NO];
    cover.releasedWhenClosed = NO;
    cover.opaque = YES;
    cover.backgroundColor = NSColor.blackColor;
    cover.level = chatWindow.level + 1;
    const auto closeCover = qScopeGuard([cover] {
        [cover orderOut:nil];
        [cover close];
    });
    [cover makeKeyAndOrderFront:nil];
    ASSERT_TRUE(NSContainsRect(cover.frame, chatWindow.frame));
    if (!waitFor([&] { return !appKitSaysVisible(); }))
    {
        GTEST_SKIP()
            << "AppKit kept the covered test window visible in this display session";
    }
    EXPECT_FALSE(WindowVisibility::canDraw(&chat));

    [cover orderOut:nil];
    chat.raise();
    chat.activateWindow();
    ASSERT_TRUE(waitFor(appKitSaysVisible));
    EXPECT_TRUE(WindowVisibility::canDraw(&chat));
}
