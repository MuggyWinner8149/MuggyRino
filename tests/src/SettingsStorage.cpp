// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "common/AccountCredentials.hpp"
#include "common/ChatterinoSetting.hpp"
#include "common/SecureCredentials.hpp"
#include "Test.hpp"
#include "util/Backup.hpp"
#include "util/FilesystemHelpers.hpp"

#include <pajlada/settings/setting.hpp>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>

#include <optional>

using namespace chatterino;
using namespace Qt::StringLiterals;

namespace {

const auto KEY = u"youtube:fixture:refresh-token"_s;
const auto TIKTOK_KEY = u"tiktok-session/fixture/example/0"_s;
const auto LEGACY = uR"({"value":"fixture-legacy-token","legacy":false})"_s;
const auto MISMATCH = uR"({"value":"fixture-other-token","migrated":true})"_s;

std::string legacySettingsPath()
{
    return "/accountCredentials/" +
           KEY.toUtf8()
               .toBase64(QByteArray::Base64UrlEncoding |
                         QByteArray::OmitTrailingEquals)
               .toStdString();
}

template <typename T, typename Operation>
ExpectedStr<T> waitForCredential(Operation start)
{
    auto result = std::make_shared<std::optional<ExpectedStr<T>>>();
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    start([result, activeLoop = QPointer(&loop)](ExpectedStr<T> output) {
        *result = std::move(output);
        if (activeLoop)
        {
            activeLoop->quit();
        }
    });
    if (!*result)
    {
        timeout.start(2000);
        loop.exec();
    }
    return result->value_or(makeUnexpected(u"Fixture callback timed out."_s));
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    return file.readAll();
}

class AccountCredentialMigrationTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(this->directory_.isValid());
        this->profile_ = QDir(this->directory_.path()).filePath(u"profile"_s);
        ASSERT_TRUE(QDir().mkpath(this->profile_));
    }

    void TearDown() override
    {
        pajlada::Settings::SettingManager::gRemoveSetting(legacySettingsPath());
    }

    ExpectedStr<QString> read(const QString &key = KEY)
    {
        return waitForCredential<QString>([&](auto callback) {
            this->store_.read(key, std::move(callback));
        });
    }

    ExpectedStr<void> write(const QString &key, const QString &value)
    {
        return waitForCredential<void>([&](auto callback) {
            this->store_.write(key, value, std::move(callback));
        });
    }

    ExpectedStr<void> remove(const QString &key = KEY)
    {
        return waitForCredential<void>([&](auto callback) {
            this->store_.remove(key, std::move(callback));
        });
    }

    QTemporaryDir directory_;
    QString profile_;
    QHash<QString, QString> vault_;
    bool saveEnabled_ = true;
    bool settingsSaveWorks_ = true;
    bool mismatchedWrite_ = false;
    AccountCredentials store_{{
        .save =
            [this] {
                return this->settingsSaveWorks_;
            },
        .canSave =
            [this] {
                return this->saveEnabled_;
            },
        .profileDirectory =
            [this] {
                return this->profile_;
            },
        .read =
            [this](const QString &key, const QString &, auto callback) {
                const auto found = this->vault_.constFind(key);
                if (found == this->vault_.constEnd())
                {
                    callback(makeUnexpected(u"Credential was not found."_s));
                    return;
                }
                callback(found.value());
            },
        .write =
            [this](const QString &key, const QString &, const QString &record,
                   auto callback) {
                this->vault_.insert(key,
                                    this->mismatchedWrite_ ? MISMATCH : record);
                callback({});
            },
        .remove =
            [this](const QString &key, const QString &, auto callback) {
                this->vault_.remove(key);
                callback({});
            },
    }};
};

TEST_F(AccountCredentialMigrationTest, ConfirmedMigrationRetriesSettingsSave)
{
    QStringSetting::set(legacySettingsPath(), LEGACY);
    this->settingsSaveWorks_ = false;

    const auto first = this->read();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(*first, u"fixture-legacy-token"_s);
    EXPECT_EQ(QStringSetting::get(legacySettingsPath()), LEGACY);
    EXPECT_EQ(this->vault_.size(), 1);

    this->settingsSaveWorks_ = true;
    const auto retry = this->read();
    ASSERT_TRUE(retry.has_value());
    EXPECT_EQ(*retry, *first);
    EXPECT_TRUE(QStringSetting::get(legacySettingsPath()).isEmpty());
}

TEST_F(AccountCredentialMigrationTest, VerificationMismatchNeverClearsLegacy)
{
    QStringSetting::set(legacySettingsPath(), LEGACY);
    this->mismatchedWrite_ = true;
    EXPECT_FALSE(this->read().has_value());
    EXPECT_FALSE(this->read().has_value());
    EXPECT_EQ(QStringSetting::get(legacySettingsPath()), LEGACY);

    this->mismatchedWrite_ = false;
    const auto retry = this->read();
    ASSERT_TRUE(retry.has_value());
    EXPECT_EQ(*retry, u"fixture-legacy-token"_s);
    EXPECT_TRUE(QStringSetting::get(legacySettingsPath()).isEmpty());
}

TEST_F(AccountCredentialMigrationTest,
       SignOutRequiresCleanupAndRejectsStaleLegacy)
{
    QStringSetting::set(legacySettingsPath(), LEGACY);
    this->settingsSaveWorks_ = false;
    ASSERT_TRUE(this->read().has_value());
    EXPECT_FALSE(this->remove().has_value());
    EXPECT_EQ(QStringSetting::get(legacySettingsPath()), LEGACY);

    this->settingsSaveWorks_ = true;
    ASSERT_TRUE(this->remove().has_value());
    QStringSetting::set(legacySettingsPath(), LEGACY);
    const auto readAfterSignOut = this->read();
    ASSERT_FALSE(readAfterSignOut.has_value());
    EXPECT_EQ(readAfterSignOut.error(), u"Credential was not found."_s);
    EXPECT_TRUE(QStringSetting::get(legacySettingsPath()).isEmpty());
    EXPECT_EQ(this->vault_.size(), 1);
    EXPECT_FALSE(this->vault_.cbegin()->contains(u"fixture-legacy-token"_s));
}

TEST_F(AccountCredentialMigrationTest,
       ExplicitReplacementRetriesSettingsCleanup)
{
    QStringSetting::set(legacySettingsPath(), LEGACY);
    this->settingsSaveWorks_ = false;
    EXPECT_FALSE(this->write(KEY, u"fixture-replaced-token"_s).has_value());
    EXPECT_EQ(QStringSetting::get(legacySettingsPath()), LEGACY);

    this->settingsSaveWorks_ = true;
    const auto retry = this->read();
    ASSERT_TRUE(retry.has_value());
    EXPECT_EQ(*retry, u"fixture-replaced-token"_s);
    EXPECT_TRUE(QStringSetting::get(legacySettingsPath()).isEmpty());
}

TEST_F(AccountCredentialMigrationTest, FreshSessionCleanupRemovesVaultEntry)
{
    ASSERT_TRUE(this->write(TIKTOK_KEY, u"fixture-cookie"_s).has_value());
    ASSERT_EQ(this->vault_.size(), 1);
    ASSERT_TRUE(this->remove(TIKTOK_KEY).has_value());
    EXPECT_TRUE(this->vault_.isEmpty());
    EXPECT_FALSE(this->read(TIKTOK_KEY).has_value());
}

TEST_F(AccountCredentialMigrationTest, ProfileIsolationAndPortableMove)
{
    ASSERT_TRUE(this->write(KEY, u"fixture-token"_s).has_value());
    EXPECT_TRUE(QStringSetting::get(legacySettingsPath()).isEmpty());

    const auto original = this->profile_;
    this->profile_ = QDir(this->directory_.path()).filePath(u"separate"_s);
    ASSERT_TRUE(QDir().mkpath(this->profile_));
    EXPECT_FALSE(this->read().has_value());

    this->profile_ = QDir(this->directory_.path()).filePath(u"moved profile"_s);
    ASSERT_TRUE(QDir().rename(original, this->profile_));
    const auto moved = this->read();
    ASSERT_TRUE(moved.has_value());
    EXPECT_EQ(*moved, u"fixture-token"_s);
    EXPECT_EQ(this->vault_.size(), 1);
}

TEST_F(AccountCredentialMigrationTest, ReadOnlyProfileDoesNotWrite)
{
    this->saveEnabled_ = false;
    QStringSetting::set(legacySettingsPath(), LEGACY);
    this->store_.migrateProfile();
    const auto readOnly = this->read();
    ASSERT_TRUE(readOnly.has_value());
    EXPECT_EQ(*readOnly, u"fixture-legacy-token"_s);
    EXPECT_FALSE(this->write(KEY, u"replacement"_s).has_value());
    EXPECT_FALSE(this->remove().has_value());
    EXPECT_EQ(QStringSetting::get(legacySettingsPath()), LEGACY);
    EXPECT_TRUE(this->vault_.isEmpty());
    EXPECT_FALSE(
        QFile::exists(QDir(this->profile_).filePath(u"provider-store-id"_s)));
}

}  // namespace

TEST(SettingsStorage, FailedSnapshotLeavesPrimaryAndAllowsRetry)
{
    using namespace pajlada::Settings;
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto path = QDir(directory.path()).filePath(u"settings.json"_s);
    auto manager = std::make_shared<SettingManager>();
    manager->saveMethod = SettingManager::SaveMethod::OnlySaveIfChanged;
    manager->setBackupEnabled();
    manager->setBackupSlots(3);
    manager->setBackupSnapshot(backup::writeSettingsSnapshot);
    Setting<int> textSize("/ui/textSize", manager);
    Setting<std::string> legacy("/accountCredentials/fixture", manager);

    textSize.setValue(12);
    legacy.setValue("fixture-old-secret");
    ASSERT_EQ(manager->save(qStringToStdPath(path)),
              SettingManager::SaveResult::Success);
    textSize.setValue(14);
    ASSERT_EQ(manager->save(), SettingManager::SaveResult::Success);
    const auto original = readFile(path);
    const auto originalBackup = readFile(path + u".bkp-1"_s);
    ASSERT_TRUE(original.contains("fixture-old-secret"));
    ASSERT_FALSE(originalBackup.isEmpty());

    ASSERT_TRUE(manager->removeSetting("/accountCredentials"));
    manager->setBackupSnapshot([](const auto &, const auto &, auto &error) {
        error = std::make_error_code(std::errc::io_error);
    });
    EXPECT_EQ(manager->save(), SettingManager::SaveResult::Failed);
    EXPECT_EQ(readFile(path), original);
    EXPECT_EQ(readFile(path + u".bkp-1"_s), originalBackup);
    EXPECT_FALSE(QFile::exists(path + u".tmp"_s));

    manager->setBackupSnapshot(backup::writeSettingsSnapshot);
    EXPECT_EQ(manager->save(), SettingManager::SaveResult::Success);
    EXPECT_FALSE(readFile(path).contains("fixture-old-secret"));
    const auto snapshot = readFile(path + u".bkp-1"_s);
    EXPECT_FALSE(snapshot.contains("fixture-old-secret"));
    EXPECT_TRUE(snapshot.contains("textSize"));
    EXPECT_EQ(manager->save(), SettingManager::SaveResult::Skipped);
}

TEST(SettingsStorage, FailedPrimaryCommitLeavesBackupHistory)
{
    using namespace pajlada::Settings;
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto path = QDir(directory.path()).filePath(u"settings.json"_s);
    const auto native = qStringToStdPath(path);
    auto manager = std::make_shared<SettingManager>();
    manager->saveMethod = SettingManager::SaveMethod::SaveManually;
    manager->setBackupEnabled();
    manager->setBackupSlots(2);
    manager->setBackupSnapshot(backup::writeSettingsSnapshot);
    Setting<int> textSize("/ui/textSize", manager);
    for (int size : {12, 14, 16})
    {
        textSize.setValue(size);
        ASSERT_EQ(manager->save(native), SettingManager::SaveResult::Success);
    }
    const auto oldest = path + u".bkp-2"_s;
    const auto newest = path + u".bkp-1"_s;
    const auto before = readFile(path);
    const auto oldestBefore = readFile(oldest);
    const auto newestBefore = readFile(newest);
    ASSERT_NE(oldestBefore, newestBefore);

    std::error_code result;
    Backup::saveWithBackup(
        native,
        {.enabled = true,
         .numSlots = 2,
         .snapshot = backup::writeSettingsSnapshot},
        [](const auto &, auto &error) {
            error = std::make_error_code(std::errc::io_error);
        },
        result);
    EXPECT_EQ(result, std::errc::io_error);
    EXPECT_EQ(readFile(path), before);
    EXPECT_EQ(readFile(oldest), oldestBefore);
    EXPECT_EQ(readFile(newest), newestBefore);
}

TEST(SettingsStorage, StaleSettingsSaveCannotRestoreClearedCredentials)
{
    using namespace pajlada::Settings;
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto path = QDir(directory.path()).filePath(u"settings.json"_s);
    const auto native = qStringToStdPath(path);

    auto first = std::make_shared<SettingManager>();
    first->saveMethod = SettingManager::SaveMethod::SaveManually;
    Setting<int> textSize("/ui/textSize", first);
    Setting<std::string> firstLogin("/accountCredentials/first", first);
    Setting<std::string> secondLogin("/accountCredentials/second", first);
    textSize.setValue(14);
    firstLogin.setValue("fixture-first-secret");
    secondLogin.setValue("fixture-second-secret");
    ASSERT_EQ(first->save(native), SettingManager::SaveResult::Success);

    auto stale = std::make_shared<SettingManager>();
    stale->saveMethod = SettingManager::SaveMethod::SaveManually;
    ASSERT_EQ(stale->load(native), SettingManager::LoadError::NoError);
    first->setBackupSnapshot(backup::writeSettingsSnapshot,
                             backup::filterClearedCredentials);
    stale->setBackupSnapshot(backup::writeSettingsSnapshot,
                             backup::filterClearedCredentials);

    ASSERT_TRUE(first->removeSetting("/accountCredentials/first"));
    ASSERT_EQ(first->save(), SettingManager::SaveResult::Success);
    EXPECT_TRUE(readFile(path).contains("fixture-second-secret"));
    ASSERT_TRUE(stale->removeSetting("/accountCredentials/second"));
    ASSERT_EQ(stale->save(), SettingManager::SaveResult::Success);
    const auto final = readFile(path);
    EXPECT_FALSE(final.contains("fixture-first-secret"));
    EXPECT_FALSE(final.contains("fixture-second-secret"));
    EXPECT_TRUE(final.contains("textSize"));
}

TEST(SettingsStorage, SettingsSnapshotRemovesAllLegacyValues)
{
    const auto snapshot = backup::settingsSnapshot(
        R"({"accountCredentials":{"first":"fixture-secret"},"ui":{"font":15},"exact":18446744073709551615,"accountCredentials":{"second":"fixture-second"}})");
    ASSERT_TRUE(snapshot.has_value());
    EXPECT_FALSE(snapshot->contains("accountCredentials"));
    EXPECT_FALSE(snapshot->contains("fixture-"));
    EXPECT_TRUE(snapshot->contains("18446744073709551615"));
    EXPECT_TRUE(snapshot->contains("font"));
}

TEST(SettingsStorage, RestoreKeepsOnlyCurrentProfileLegacyValues)
{
    const auto snapshot = backup::settingsSnapshot(
        R"({"accountCredentials":{"first":"old-fixture"},"ui":{"font":21}})",
        R"({"accountCredentials":{"second":"current-fixture"},"ui":{"font":13}})");
    ASSERT_TRUE(snapshot.has_value());
    EXPECT_TRUE(snapshot->contains("current-fixture"));
    EXPECT_FALSE(snapshot->contains("old-fixture"));
    EXPECT_TRUE(snapshot->contains("21"));
}

#if defined(Q_OS_WIN) && defined(MUGGYRINO_TEST_NATIVE_CREDENTIALS)
TEST(SettingsStorage, WindowsProtectsAndRemovesFullSizeSessionPart)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto secret = u"fixture-ASCII012"_s.repeated(2048);
    ASSERT_EQ(secret.size(), 32 * 1024);
    const auto write = waitForCredential<void>([&](auto callback) {
        SecureCredentials::write(TIKTOK_KEY, secret, std::move(callback),
                                 directory.path());
    });
    ASSERT_TRUE(write.has_value());
    const QDir vault(directory.filePath(u"provider-credentials"_s));
    const auto files = vault.entryList(QDir::Files);
    ASSERT_EQ(files.size(), 1);
    const auto ciphertext = readFile(vault.filePath(files.front()));
    EXPECT_FALSE(ciphertext.isEmpty());
    EXPECT_FALSE(ciphertext.contains(secret.toUtf8().first(64)));

    const auto read = waitForCredential<QString>([&](auto callback) {
        SecureCredentials::read(TIKTOK_KEY, std::move(callback),
                                directory.path());
    });
    ASSERT_TRUE(read.has_value());
    EXPECT_EQ(*read, secret);
    const auto removed = waitForCredential<void>([&](auto callback) {
        SecureCredentials::remove(TIKTOK_KEY, std::move(callback),
                                  directory.path());
    });
    ASSERT_TRUE(removed.has_value());
    EXPECT_TRUE(vault.entryList(QDir::Files).isEmpty());
}
#endif
