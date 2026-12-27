// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/helper/GifTimer.hpp"

#include "singletons/Settings.hpp"
#include "Test.hpp"
#include "util/WindowVisibility.hpp"

#include <QEventLoop>
#include <QGuiApplication>
#include <QPalette>
#include <QScreen>
#include <QScopeGuard>
#include <QWidget>

using namespace chatterino;
using namespace std::chrono_literals;

namespace {

void letGifClockTick()
{
    QEventLoop loop;
    QTimer::singleShot(100ms, &loop, &QEventLoop::quit);
    loop.exec();
}

bool waitFor(const auto &check)
{
    for (int attempt = 0; attempt < 15; ++attempt)
    {
        letGifClockTick();
        if (check())
        {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST(GifTimerTest, PausesWithoutDrawableWindowsAndResumes)
{
    auto *settings = getSettings();
    const bool animateEmotes = settings->animateEmotes;
    const bool animationsWhenFocused = settings->animationsWhenFocused;
    auto restoreSettings = qScopeGuard([&] {
        settings->animateEmotes = animateEmotes;
        settings->animationsWhenFocused = animationsWhenFocused;
    });
    settings->animateEmotes = true;
    settings->animationsWhenFocused = false;

    GIFTimer gifTimer;
    gifTimer.initialize();
    QWidget chat;
    QWidget popup(nullptr, Qt::Tool);

    auto position = gifTimer.position();
    letGifClockTick();
    EXPECT_FALSE(gifTimer.shouldAnimate());
    EXPECT_EQ(gifTimer.position(), position);

    chat.show();
    chat.raise();
    chat.activateWindow();
    EXPECT_TRUE(waitFor([&] { return gifTimer.position() > position; }));
    EXPECT_TRUE(gifTimer.shouldAnimate());

    chat.showMinimized();
    QCoreApplication::processEvents();
    position = gifTimer.position();
    letGifClockTick();
    EXPECT_FALSE(gifTimer.shouldAnimate());
    EXPECT_EQ(gifTimer.position(), position);

    popup.show();
    popup.raise();
    popup.activateWindow();
    EXPECT_TRUE(waitFor([&] { return gifTimer.position() > position; }));
    EXPECT_TRUE(gifTimer.shouldAnimate());

    popup.hide();
    chat.showNormal();
    chat.raise();
    chat.activateWindow();
    position = gifTimer.position();
    EXPECT_TRUE(waitFor([&] { return gifTimer.position() > position; }));
    EXPECT_TRUE(gifTimer.shouldAnimate());

    settings->animateEmotes = false;
    position = gifTimer.position();
    letGifClockTick();
    EXPECT_FALSE(gifTimer.shouldAnimate());
    EXPECT_EQ(gifTimer.position(), position);
}

TEST(GifTimerTest, MacCoveredWindowBecomesDrawableAgain)
{
    if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
    {
        GTEST_SKIP() << "Requires the native Cocoa window system";
    }

    const auto center =
        QGuiApplication::primaryScreen()->availableGeometry().center();
    const QRect chatGeometry(center - QPoint(110, 90), QSize(220, 180));
    QWidget chat(nullptr, Qt::FramelessWindowHint);
    chat.setGeometry(chatGeometry);
    chat.show();
    chat.raise();
    chat.activateWindow();
    const auto waitForState = [&](bool drawable) {
        return waitFor([&] { return WindowVisibility::canDraw(&chat) == drawable; });
    };
    ASSERT_TRUE(waitForState(true));

    QWidget cover(nullptr, Qt::Window);
    cover.setWindowOpacity(1);
    cover.setAutoFillBackground(true);
    auto coverPalette = cover.palette();
    coverPalette.setColor(QPalette::Window, Qt::black);
    cover.setPalette(coverPalette);
    cover.setGeometry(chat.frameGeometry().adjusted(-40, -40, 40, 40));
    cover.show();
    cover.raise();
    cover.activateWindow();
    ASSERT_TRUE(waitFor([&] {
        return cover.frameGeometry().contains(chat.frameGeometry());
    }));
    EXPECT_TRUE(waitForState(false));
    EXPECT_TRUE(WindowVisibility::canDraw(&cover));

    cover.hide();
    chat.raise();
    chat.activateWindow();
    EXPECT_TRUE(waitForState(true));
}
