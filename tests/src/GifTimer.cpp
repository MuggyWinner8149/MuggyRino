// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/helper/GifTimer.hpp"

#include "singletons/Settings.hpp"
#include "Test.hpp"

#include <QEventLoop>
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
    letGifClockTick();
    EXPECT_TRUE(gifTimer.shouldAnimate());
    EXPECT_GT(gifTimer.position(), position);

    chat.showMinimized();
    QCoreApplication::processEvents();
    position = gifTimer.position();
    letGifClockTick();
    EXPECT_FALSE(gifTimer.shouldAnimate());
    EXPECT_EQ(gifTimer.position(), position);

    popup.show();
    letGifClockTick();
    EXPECT_TRUE(gifTimer.shouldAnimate());
    EXPECT_GT(gifTimer.position(), position);

    popup.hide();
    chat.showNormal();
    position = gifTimer.position();
    letGifClockTick();
    EXPECT_TRUE(gifTimer.shouldAnimate());
    EXPECT_GT(gifTimer.position(), position);

    settings->animateEmotes = false;
    position = gifTimer.position();
    letGifClockTick();
    EXPECT_FALSE(gifTimer.shouldAnimate());
    EXPECT_EQ(gifTimer.position(), position);
}
