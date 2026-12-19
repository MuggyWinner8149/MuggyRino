// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "singletons/Updates.hpp"

#include "common/Version.hpp"
#include "singletons/MuggyRinoUpdater.hpp"
#include "Test.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <semver/semver.hpp>

using namespace chatterino;
using namespace Qt::StringLiterals;

TEST(Updates, MustBeDowngrade)
{
    EXPECT_TRUE(Updates::isDowngradeOf("1.0.0", "2.4.5"))
        << "1.0.0 must be a downgrade of 2.4.5";
    EXPECT_TRUE(Updates::isDowngradeOf("2.0.0", "2.4.5"))
        << "2.0.0 must be a downgrade of 2.4.5";
    EXPECT_TRUE(Updates::isDowngradeOf("2.4.0", "2.4.5"))
        << "2.4.0 must be a downgrade of 2.4.5";
    EXPECT_TRUE(Updates::isDowngradeOf("2.4.4-beta", "2.4.5"))
        << "2.4.4-beta must be a downgrade of 2.4.5";
    EXPECT_TRUE(Updates::isDowngradeOf("2.4.5-beta", "2.4.5"))
        << "2.4.5-beta must be a downgrade of 2.4.5";
    EXPECT_TRUE(Updates::isDowngradeOf("2.4.5-beta.1", "2.4.5-beta.2"))
        << "2.4.5-beta.1 must be a downgrade of 2.4.5-beta.2";
    EXPECT_TRUE(Updates::isDowngradeOf("2.4.5-beta", "2.4.5-beta.2"))
        << "2.4.5-beta must be a downgrade of 2.4.5-beta.2";
    EXPECT_TRUE(Updates::isDowngradeOf("2.4.5-beta.2", "2.4.6-beta.1"))
        << "2.4.5-beta.2 must be a downgrade of 2.4.6-beta.1";
    EXPECT_TRUE(Updates::isDowngradeOf("2.5.4", "2.5.5-beta.1"))
        << "2.5.4 must be a downgrade of 2.5.5-beta.1";
}

TEST(Updates, MustNotBeDowngrade)
{
    EXPECT_FALSE(Updates::isDowngradeOf("2.4.5", "2.4.5"))
        << "2.4.5 must not be a downgrade of 2.4.5";
    EXPECT_FALSE(Updates::isDowngradeOf("2.4.5", "2.4.5-beta"))
        << "2.4.5 must not be a downgrade of 2.4.5-beta";
}

TEST(Updates, ValidateCurrentVersion)
{
    EXPECT_NO_THROW([[maybe_unused]] auto v = semver::from_string(
                        Version::instance().version().toStdString()))
        << "Current version must be valid semver";
    EXPECT_EQ(Version::instance().version(), MUGGYRINO_EXPECTED_VERSION);
}

namespace {

const auto RELEASE_REPOSITORY = u"example/MuggyRino"_s;

QJsonObject releaseAsset(const QString &name)
{
    return {{"name"_L1, name},
            {"size"_L1, 42000},
            {"state"_L1, u"uploaded"_s},
            {"digest"_L1, u"sha256:"_s + QString(64, u'A')},
            {"browser_download_url"_L1, u"https://example.invalid/wrong"_s}};
}

QJsonObject releaseResponse(const QJsonArray &assets)
{
    return {{"tag_name"_L1, u"v1.10.2"_s},
            {"draft"_L1, false},
            {"prerelease"_L1, false},
            {"body"_L1, u"Release notes"_s},
            {"assets"_L1, assets},
            {"html_url"_L1, u"https://example.invalid/wrong"_s}};
}

}  // namespace

TEST(Updates, SelectsExactMuggyRinoPackageForBuild)
{
    const auto response = releaseResponse({
        releaseAsset(u"MuggyRino-windows-x64-portable.zip"_s),
        releaseAsset(u"MuggyRino-windows-arm64-portable.zip"_s),
        releaseAsset(u"MuggyRino-windows-arm64-setup.exe"_s),
        releaseAsset(u"MuggyRino-windows-x64-setup.exe"_s),
        releaseAsset(u"MuggyRino-linux-x86_64.AppImage"_s),
        releaseAsset(u"MuggyRino-linux-aarch64.AppImage"_s),
        releaseAsset(u"MuggyRino-macos-universal.dmg"_s),
    });
    const auto windows = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::WindowsX64);
    ASSERT_TRUE(windows);
    EXPECT_EQ(windows->version, QVersionNumber(1, 10, 2));
    EXPECT_EQ(windows->releasePage.toString(),
              u"https://github.com/example/MuggyRino/releases/tag/v1.10.2"_s);
    EXPECT_EQ(windows->downloadUrl.toString(),
              u"https://github.com/example/MuggyRino/releases/download/v1.10.2/"
              u"MuggyRino-windows-x64-setup.exe"_s);
    EXPECT_EQ(windows->downloadSha256, QByteArray(64, 'a'));
    EXPECT_EQ(windows->downloadSize, 42000);
    EXPECT_EQ(windows->notes, u"Release notes"_s);

    const auto portable =
        parseMuggyRinoRelease(RELEASE_REPOSITORY, response,
                              MuggyRinoPackageTarget::WindowsX64Portable);
    ASSERT_TRUE(portable);
    EXPECT_EQ(portable->downloadUrl.fileName(),
              u"MuggyRino-windows-x64-portable.zip"_s);

    const auto mac = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::MacUniversal);
    ASSERT_TRUE(mac);
    EXPECT_EQ(mac->downloadUrl.fileName(), u"MuggyRino-macos-universal.dmg"_s);

    const auto arm = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::WindowsArm64);
    ASSERT_TRUE(arm);
    EXPECT_EQ(arm->downloadUrl.fileName(),
              u"MuggyRino-windows-arm64-setup.exe"_s);

    const auto portableArm = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response,
        MuggyRinoPackageTarget::WindowsArm64Portable);
    ASSERT_TRUE(portableArm);
    EXPECT_EQ(portableArm->downloadUrl.fileName(),
              u"MuggyRino-windows-arm64-portable.zip"_s);

    const auto linux = parseMuggyRinoRelease(RELEASE_REPOSITORY, response,
                                             MuggyRinoPackageTarget::LinuxX64);
    ASSERT_TRUE(linux);
    EXPECT_EQ(linux->downloadUrl.fileName(),
              u"MuggyRino-linux-x86_64.AppImage"_s);

    const auto linuxArm = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::LinuxArm64);
    ASSERT_TRUE(linuxArm);
    EXPECT_EQ(linuxArm->downloadUrl.fileName(),
              u"MuggyRino-linux-aarch64.AppImage"_s);

    const auto managedLinux = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::LinuxManaged);
    ASSERT_TRUE(managedLinux);
    EXPECT_TRUE(managedLinux->downloadUrl.isEmpty());
    EXPECT_EQ(managedLinux->version, QVersionNumber(1, 10, 2));
}

TEST(Updates, SelectsAnExplicitMacPreviewOnlyAsAFallback)
{
    const auto preview = releaseAsset(u"MuggyRino-macos-universal-preview.dmg"_s);
    auto result = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, releaseResponse({preview}),
        MuggyRinoPackageTarget::MacUniversal);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->isMacPreview);
    EXPECT_EQ(result->downloadUrl.fileName(),
              u"MuggyRino-macos-universal-preview.dmg"_s);

    result = parseMuggyRinoRelease(
        RELEASE_REPOSITORY,
        releaseResponse({preview, releaseAsset(u"MuggyRino-macos-universal.dmg"_s)}),
        MuggyRinoPackageTarget::MacUniversal);
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->isMacPreview);
    EXPECT_EQ(result->downloadUrl.fileName(), u"MuggyRino-macos-universal.dmg"_s);

    result = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, releaseResponse({preview}),
        MuggyRinoPackageTarget::WindowsX64);
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->isMacPreview);
    EXPECT_TRUE(result->downloadUrl.isEmpty());
}

TEST(Updates, KeepsTheInstallationTypeAndRejectsUnavailablePackages)
{
    auto installer = releaseAsset(u"MuggyRino-windows-x64-setup.exe"_s);
    installer.insert("state"_L1, u"open"_s);
    auto portable = releaseAsset(u"MuggyRino-windows-x64-portable.zip"_s);
    portable.insert("digest"_L1, u"sha256:not-a-digest"_s);
    const auto response = releaseResponse({installer, portable});

    const auto windows = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::WindowsX64);
    ASSERT_TRUE(windows);
    EXPECT_TRUE(windows->downloadUrl.isEmpty());

    const auto portableBuild = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response,
        MuggyRinoPackageTarget::WindowsX64Portable);
    ASSERT_TRUE(portableBuild);
    EXPECT_EQ(portableBuild->downloadUrl.fileName(),
              u"MuggyRino-windows-x64-portable.zip"_s);
    EXPECT_TRUE(portableBuild->downloadSha256.isEmpty());

    const auto arm = parseMuggyRinoRelease(
        RELEASE_REPOSITORY, response, MuggyRinoPackageTarget::WindowsArm64);
    ASSERT_TRUE(arm);
    EXPECT_TRUE(arm->downloadUrl.isEmpty());
    EXPECT_EQ(arm->downloadSize, 0);

    portable.insert("size"_L1, 0);
    const auto empty =
        parseMuggyRinoRelease(RELEASE_REPOSITORY, releaseResponse({portable}),
                              MuggyRinoPackageTarget::WindowsX64);
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->downloadUrl.isEmpty());
}

TEST(Updates, RejectsWrongRepositoryAndInvalidReleaseVersions)
{
    constexpr auto TARGET = MuggyRinoPackageTarget::MacUniversal;
    auto response = releaseResponse({});
    EXPECT_FALSE(
        parseMuggyRinoRelease(u"example/Moltorino"_s, response, TARGET));
    EXPECT_FALSE(
        parseMuggyRinoRelease(u"example/MuggyRino/.."_s, response, TARGET));

    response.insert("prerelease"_L1, true);
    EXPECT_FALSE(parseMuggyRinoRelease(RELEASE_REPOSITORY, response, TARGET));
    response.insert("prerelease"_L1, false);
    response.insert("draft"_L1, true);
    EXPECT_FALSE(parseMuggyRinoRelease(RELEASE_REPOSITORY, response, TARGET));
    response.insert("draft"_L1, false);

    for (const auto &tag : {u"v1.10.2-beta"_s, u"v1.10.2/../../wrong"_s,
                            u"v1.10.2\n"_s, u"v01.10.2"_s})
    {
        response.insert("tag_name"_L1, tag);
        EXPECT_FALSE(
            parseMuggyRinoRelease(RELEASE_REPOSITORY, response, TARGET));
    }
}
