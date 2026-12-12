// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/CreatorGroups.hpp"
#include "util/OpenChannelTarget.hpp"

#include "Test.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QPointer>
#include <QTemporaryDir>

#include <memory>

using namespace chatterino;

TEST(OpenChannelTarget, DetectsProviderAndExtractsJoinTarget)
{
    const auto twitch =
        parseOpenChannelLink(u" https://www.twitch.tv/Example_Name?ref=share ");
    ASSERT_TRUE(twitch);
    EXPECT_EQ(twitch->platform, OpenChannelPlatform::Twitch);
    EXPECT_EQ(twitch->source, QStringLiteral("example_name"));

    const auto kick = parseOpenChannelLink(u"kick.com/example_name");
    ASSERT_TRUE(kick);
    EXPECT_EQ(kick->platform, OpenChannelPlatform::Kick);
    EXPECT_EQ(kick->source, QStringLiteral("example_name"));

    const auto youtube = parseOpenChannelLink(u"https://youtu.be/dQw4w9WgXcQ");
    ASSERT_TRUE(youtube);
    EXPECT_EQ(youtube->platform, OpenChannelPlatform::YouTube);
    EXPECT_TRUE(youtube->source.contains(QStringLiteral("dQw4w9WgXcQ")));

    const auto tiktok =
        parseOpenChannelLink(u"https://www.tiktok.com/@example/live");
    ASSERT_TRUE(tiktok);
    EXPECT_EQ(tiktok->platform, OpenChannelPlatform::TikTok);
    EXPECT_TRUE(tiktok->source.contains(QStringLiteral("example")));
}

TEST(OpenChannelTarget, RejectsSpoofedHostsAndOtherDestinations)
{
    for (const auto *text : {u"ftp://twitch.tv/valid_name",
                             u"https://twitch.tv.evil.example/valid_name",
                             u"https://twitch.tv@evil.example/valid_name",
                             u"https://evil.example@twitch.tv/valid_name",
                             u"https://www.twitch.tv/directory",
                             u"https://kick.com/example/clip/abc",
                             u"https://www.youtube.com/feed/subscriptions",
                             u"https://www.tiktok.com/@example/video/123"})
    {
        EXPECT_FALSE(parseOpenChannelLink(QStringView(text)))
            << QString::fromUtf16(text).toStdString();
    }
}

TEST(CreatorGroups, ManagedDialogCanCloseOrLoseItsOwner)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    auto owner = std::make_unique<QWidget>();
    owner->show();
    int completed = 0;

    ASSERT_TRUE(manageCreatorGroups(owner.get(), profile.path(), true,
                                   [&completed] { ++completed; }));
    QPointer dialog(owner->findChild<QDialog *>());
    ASSERT_TRUE(dialog);
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_FALSE(dialog);
    EXPECT_EQ(completed, 1);

    ASSERT_TRUE(manageCreatorGroups(owner.get(), profile.path(), true,
                                   [&completed] { ++completed; }));
    dialog = owner->findChild<QDialog *>();
    ASSERT_TRUE(dialog);
    owner.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_FALSE(dialog);
    EXPECT_EQ(completed, 1);
}
