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
