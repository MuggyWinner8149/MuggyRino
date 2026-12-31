// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "singletons/MuggyRinoUpdater.hpp"
#include "util/Clipboard.hpp"
#include "util/MuggyRinoPackageUpdate.hpp"
#include "widgets/settingspages/AboutHero.hpp"

#include <gtest/gtest.h>
#include <QApplication>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QToolButton>

#include <algorithm>

namespace chatterino {

struct MuggyRinoUpdatesUiFixture {
    static void offer(MuggyRinoUpdater &updater, QUrl download,
                      bool macPreview = false)
    {
        updater.release_ = MuggyRinoRelease{
            .version = {1, 42, 3},
            .releasePage = QUrl(QStringLiteral(
                "https://github.com/example/MuggyRino/releases/tag/v1.42.3")),
            .notes = QStringLiteral("Release note line.\n").repeated(60),
            .downloadUrl = std::move(download),
            .downloadSha256 = {},
            .isMacPreview = macPreview,
        };
        updater.setStatus(MuggyRinoUpdater::Status::Available,
                          QStringLiteral("MuggyRino 1.42.3 is available."));
    }

    static void setProgress(MuggyRinoUpdater &updater,
                            MuggyRinoUpdater::PackageStatus status, int percent)
    {
        updater.packageStatus_ = status;
        updater.downloadPercent_ = percent;
        updater.changed.invoke();
    }

    static auto classifyVerifierFailure(const QByteArray &error)
    {
        return MuggyRinoAttestationCheck::classifyFailure(error);
    }

    static MuggyRinoPackageUpdate *prepareDownload(MuggyRinoUpdater &updater)
    {
        updater.package_ = std::make_unique<MuggyRinoPackageUpdate>();
        if (updater.release_)
        {
            updater.release_->downloadSha256 = QByteArray(64, 'a');
            updater.release_->downloadSize = 8192;
        }
        updater.downloadPercent_ = 100;
        return updater.package_.get();
    }

    static MuggyRinoPackageUpdate *currentDownload(MuggyRinoUpdater &updater)
    {
        return updater.package_.get();
    }

    static void finishCheck(MuggyRinoUpdater &updater,
                            MuggyRinoAttestationCheck::Result result,
                            bool retryRequired = false)
    {
        updater.finishSignedCheck(std::move(result), retryRequired);
    }

    static auto installAppImage(
        const QString &download, QByteArrayView expected,
        const QString &destination,
        const std::function<bool()> &originMatches = [] {
            return true;
        })
    {
        return MuggyRinoPackageUpdate::installAppImage(
            download, expected.size(),
            QCryptographicHash::hash(expected, QCryptographicHash::Sha256),
            destination, originMatches);
    }

    static bool finishRestart(MuggyRinoUpdater &updater,
                              MuggyRinoPackageUpdate::RestartResult result,
                              QString error = {})
    {
        return updater.finishRestart(result, std::move(error));
    }

    static void showVerified(MuggyRinoUpdater &updater)
    {
        updater.signedCheckMessage_ = QStringLiteral("Verified from MuggyRino’s GitHub build.");
        setProgress(updater, MuggyRinoUpdater::PackageStatus::Ready, 100);
    }
};

TEST(MuggyRinoUpdatesUi, MacPreviewReadyExplainsReplacingAndReopening)
{
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater, QUrl(QStringLiteral(
                     "https://github.com/example/MuggyRino/releases/download/"
                     "v1.42.3/MuggyRino-macos-universal-preview.dmg")),
        true);
    MuggyRinoUpdatesUiFixture::showVerified(updater);
    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    dialog->resize(350, dialog->height());
    QApplication::processEvents();
    const auto labels = dialog->findChildren<QLabel *>();
    EXPECT_TRUE(std::ranges::any_of(labels, [](const QLabel *label) {
        const auto text = label->text();
        return text.contains(QStringLiteral("choose Replace")) &&
               text.contains(QStringLiteral("Reopen MuggyRino from Applications")) &&
               text.contains(QStringLiteral("Settings → About for version 1.42.3"));
    }));
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto open = std::ranges::find_if(buttons, [](auto *button) {
        return button->text() == QStringLiteral("Open disk image");
    });
    ASSERT_NE(open, buttons.end());
    EXPECT_TRUE((*open)->isVisible());
    EXPECT_TRUE(dialog->rect().contains((*open)->geometry()));
}

TEST(MuggyRinoUpdatesUi, AvailableUpdateFitsNarrowDialog)
{
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater,
        QUrl(QStringLiteral("https://github.com/example/MuggyRino/releases/"
                            "download/v1.42.3/MuggyRino-macos-universal.dmg")));
    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    dialog->resize(350, dialog->height());
    QApplication::processEvents();
    EXPECT_LE(dialog->width(), 350);

    const auto *notes = dialog->findChild<QPlainTextEdit *>();
    ASSERT_NE(notes, nullptr);
    EXPECT_TRUE(notes->isVisible());
    EXPECT_TRUE(notes->isReadOnly());
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto download = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Download update");
    });
    ASSERT_NE(download, buttons.end());
    EXPECT_TRUE((*download)->isVisible());

    const auto *content = dialog->findChild<QScrollArea *>();
    ASSERT_NE(content, nullptr);
    const auto labels = content->widget()->findChildren<QLabel *>(
        QString{}, Qt::FindDirectChildrenOnly);
    ASSERT_EQ(labels.size(), 3);
    EXPECT_TRUE(labels.front()->text().contains(QStringLiteral("1.42.3")));
    EXPECT_LT(labels.back()->geometry().bottom(), notes->geometry().top());
    EXPECT_LT(content->geometry().bottom(), (*download)->geometry().top());
    EXPECT_TRUE(dialog->rect().contains((*download)->geometry()));

    MuggyRinoUpdatesUiFixture::offer(updater, {});
    EXPECT_EQ((*download)->text(), QStringLiteral("View release"));
}

TEST(MuggyRinoUpdatesUi, DownloadContinuesWhenTheCardIsClosed)
{
    using Status = MuggyRinoUpdater::PackageStatus;
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater, QUrl(QStringLiteral(
                     "https://github.com/example/MuggyRino/releases/download/"
                     "v1.42.3/MuggyRino-macos-universal-preview.dmg")));
    MuggyRinoUpdatesUiFixture::setProgress(updater, Status::Downloading, 21);
    EXPECT_EQ(updater.indicatorText(), QStringLiteral("21%"));
    EXPECT_EQ(updater.indicatorTooltip(),
              QStringLiteral("Downloading update: 21%\nTarget version: 1.42.3"));

    updater.showDialog(&parent, false);
    auto *card = parent.findChild<QDialog *>();
    ASSERT_NE(card, nullptr);
    auto *progress = card->findChild<QProgressBar *>();
    ASSERT_NE(progress, nullptr);
    EXPECT_EQ(progress->value(), 21);
    card->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(updater.packageStatus(), Status::Downloading);
    EXPECT_EQ(updater.downloadPercent(), 21);

    MuggyRinoUpdatesUiFixture::setProgress(updater, Status::Downloading, 76);
    updater.showDialog(&parent, false);
    card = parent.findChild<QDialog *>();
    ASSERT_NE(card, nullptr);
    progress = card->findChild<QProgressBar *>();
    ASSERT_NE(progress, nullptr);
    EXPECT_EQ(progress->value(), 76);

    const auto buttons = card->findChildren<QPushButton *>();
    const auto cancel = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Cancel download");
    });
    ASSERT_NE(cancel, buttons.end());
    (*cancel)->click();
    EXPECT_EQ(updater.packageStatus(), Status::Idle);
    EXPECT_FALSE(progress->isVisible());

    MuggyRinoUpdatesUiFixture::setProgress(updater, Status::Ready, 100);
    card->resize(350, card->height());
    QApplication::processEvents();
    const auto open = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Open disk image");
    });
    ASSERT_NE(open, buttons.end());
    EXPECT_TRUE((*open)->isVisible());
    EXPECT_TRUE(card->rect().contains((*open)->geometry()));
    EXPECT_FALSE(card->findChild<QPlainTextEdit *>()->isVisible());
}

TEST(MuggyRinoUpdatesUi, VerificationFailureHasItsOwnWarning)
{
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater, QUrl(QStringLiteral(
                     "https://github.com/example/MuggyRino/releases/download/"
                     "v1.42.3/MuggyRino-macos-universal.dmg")));
    MuggyRinoUpdatesUiFixture::setProgress(
        updater, MuggyRinoUpdater::PackageStatus::VerificationFailed, 99);
    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    dialog->resize(350, 230);
    QApplication::processEvents();

    EXPECT_EQ(updater.indicatorText(), QStringLiteral("Update blocked"));
    EXPECT_FALSE(dialog->findChild<QProgressBar *>()->isVisible());
    EXPECT_FALSE(dialog->findChild<QPlainTextEdit *>()->isVisible());
    const auto buttons = dialog->findChildren<QPushButton *>();
    for (const auto &label : {"Retry download", "Details"})
    {
        const auto button = std::ranges::find_if(buttons, [label](const auto *item) {
            return item->text() == QString::fromLatin1(label);
        });
        ASSERT_NE(button, buttons.end());
        EXPECT_TRUE((*button)->isVisible());
    }
}

TEST(MuggyRinoUpdatesUi, PausedVerificationKeepsDownloadAndRequiresRetry)
{
    using Outcome = MuggyRinoAttestationCheck::Outcome;
    using Status = MuggyRinoUpdater::PackageStatus;
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater,
        QUrl(QStringLiteral("https://github.com/example/MuggyRino/releases/"
                            "download/v1.42.3/MuggyRino-macos-universal.dmg")));
    const auto *download = MuggyRinoUpdatesUiFixture::prepareDownload(updater);
    const auto offline = MuggyRinoUpdatesUiFixture::classifyVerifierFailure(
        "error initializing sigstore verifier: network is down");
    ASSERT_EQ(offline.outcome, Outcome::Retryable);
    MuggyRinoUpdatesUiFixture::finishCheck(updater, offline);

    ASSERT_EQ(updater.packageStatus(), Status::VerificationPaused);
    EXPECT_EQ(updater.indicatorText(), QStringLiteral("Retry verification"));
    EXPECT_TRUE(updater.hasActivePackage());
    EXPECT_TRUE(updater.canDownloadPackage());
    EXPECT_TRUE(updater.canRetrySignedCheck());
    updater.openDownloadedPackage();
    EXPECT_FALSE(updater.restartToApply());
    updater.downloadPackage();
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::currentDownload(updater), download);

    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    dialog->resize(350, dialog->height());
    QApplication::processEvents();
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto retry = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Retry verification");
    });
    ASSERT_NE(retry, buttons.end());
    EXPECT_TRUE((*retry)->isVisible());
    EXPECT_TRUE(dialog->rect().contains((*retry)->geometry()));
    EXPECT_TRUE(std::ranges::none_of(buttons, [](const auto *button) {
        return button->isVisible() &&
               button->text() == QStringLiteral("Open disk image");
    }));

    MuggyRinoUpdatesUiFixture::finishCheck(
        updater, {Outcome::Unavailable, {}, {}}, true);
    EXPECT_EQ(updater.packageStatus(), Status::VerificationPaused);
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::currentDownload(updater), download);
    MuggyRinoUpdatesUiFixture::finishCheck(updater, {Outcome::Verified, {}, {}},
                                           true);
    EXPECT_EQ(updater.packageStatus(), Status::Ready);
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::currentDownload(updater), download);
}

TEST(MuggyRinoUpdatesUi, SignatureRejectionStillBlocksInstalling)
{
    using Outcome = MuggyRinoAttestationCheck::Outcome;
    using Status = MuggyRinoUpdater::PackageStatus;
    auto rejection = MuggyRinoUpdatesUiFixture::classifyVerifierFailure(
        "Signature does not match the selected workflow (see http "
        "documentation)");
    ASSERT_EQ(rejection.outcome, Outcome::Rejected);
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::classifyVerifierFailure(
                  "HTTP 503: try later")
                  .outcome,
              Outcome::Retryable);
    MuggyRinoUpdater updater;
    MuggyRinoUpdatesUiFixture::prepareDownload(updater);
    MuggyRinoUpdatesUiFixture::finishCheck(updater, std::move(rejection), true);
    EXPECT_EQ(updater.packageStatus(), Status::VerificationFailed);
    EXPECT_FALSE(updater.canRetrySignedCheck());
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::currentDownload(updater), nullptr);
}

namespace {

bool writeFixture(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) &&
           file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readFixture(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

}  // namespace

TEST(MuggyRinoUpdatesUi, AppImageInstallRetryReusesTheVerifiedFile)
{
    using Result = MuggyRinoPackageUpdate::RestartResult;
    const QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const auto download = dir.filePath(QStringLiteral("download.AppImage"));
    const auto destination =
        dir.filePath(QStringLiteral("install/MuggyRino.AppImage"));
    const QByteArray expected("verified package bytes");
    ASSERT_TRUE(writeFixture(download, expected));

    // The install directory is unavailable on the first attempt.
    const auto failed = MuggyRinoUpdatesUiFixture::installAppImage(
        download, expected, destination);
    EXPECT_EQ(failed.result, Result::RetryableFailure);
    EXPECT_FALSE(failed.message.isEmpty());
    EXPECT_EQ(readFixture(download), expected);
    EXPECT_FALSE(QFile::exists(destination));

    ASSERT_TRUE(QDir().mkpath(QFileInfo(destination).absolutePath()));
    ASSERT_TRUE(writeFixture(destination, "previous installation"));
    const auto retry = MuggyRinoUpdatesUiFixture::installAppImage(
        download, expected, destination);
    EXPECT_EQ(retry.result, Result::Installed);
    EXPECT_EQ(readFixture(destination), expected);
    EXPECT_EQ(readFixture(download), expected);
}

TEST(MuggyRinoUpdatesUi, AppImageInstallRetryBlocksChangedOrMissingFiles)
{
    using Result = MuggyRinoPackageUpdate::RestartResult;
    const QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const auto download = dir.filePath(QStringLiteral("download.AppImage"));
    const auto destination = dir.filePath(QStringLiteral("MuggyRino.AppImage"));
    const QByteArray expected("verified package bytes");
    auto changed = expected;
    changed[0] = 'V';
    ASSERT_TRUE(writeFixture(download, changed));
    ASSERT_TRUE(writeFixture(destination, "previous installation"));

    EXPECT_EQ(MuggyRinoUpdatesUiFixture::installAppImage(download, expected,
                                                         destination)
                  .result,
              Result::VerificationFailed);
    EXPECT_EQ(readFixture(destination), "previous installation");

    ASSERT_TRUE(QFile::remove(download));
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::installAppImage(download, expected,
                                                         destination)
                  .result,
              Result::VerificationFailed);
    EXPECT_EQ(readFixture(destination), "previous installation");
}

TEST(MuggyRinoUpdatesUi,
     AppImageInstallRetryRechecksTheRunningImageBeforeCommit)
{
    using Result = MuggyRinoPackageUpdate::RestartResult;
    const QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const auto download = dir.filePath(QStringLiteral("download.AppImage"));
    const auto destination = dir.filePath(QStringLiteral("MuggyRino.AppImage"));
    const QByteArray expected("verified package bytes");
    ASSERT_TRUE(writeFixture(download, expected));
    ASSERT_TRUE(writeFixture(destination, "previous installation"));

    int originChecks = 0;
    const auto result = MuggyRinoUpdatesUiFixture::installAppImage(
        download, expected, destination, [&] {
            return ++originChecks == 1;
        });
    EXPECT_EQ(originChecks, 2);
    EXPECT_EQ(result.result, Result::RetryableFailure);
    EXPECT_EQ(readFixture(destination), "previous installation");
    EXPECT_EQ(readFixture(download), expected);
}

TEST(MuggyRinoUpdatesUi, AppImageInstallRetryOffersInstallWithoutRedownloading)
{
    using Result = MuggyRinoPackageUpdate::RestartResult;
    using Status = MuggyRinoUpdater::PackageStatus;
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater, QUrl(QStringLiteral(
                     "https://github.com/example/MuggyRino/releases/"
                     "download/v1.42.3/MuggyRino-linux-x86_64.AppImage")));
    auto *download = MuggyRinoUpdatesUiFixture::prepareDownload(updater);
    MuggyRinoUpdatesUiFixture::showVerified(updater);
    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);

    EXPECT_FALSE(MuggyRinoUpdatesUiFixture::finishRestart(
        updater, Result::RetryableFailure,
        QStringLiteral("Could not write the replacement AppImage.")));
    ASSERT_EQ(updater.packageStatus(), Status::InstallPaused);
    EXPECT_TRUE(updater.hasActivePackage());
    ASSERT_TRUE(updater.canDownloadPackage());
    EXPECT_EQ(updater.indicatorText(), QStringLiteral("Retry install"));
    updater.downloadPackage();
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::currentDownload(updater), download);

    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto retry = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Retry install");
    });
    ASSERT_NE(retry, buttons.end());
    for (const auto width : {450, 350})
    {
        dialog->resize(width, dialog->height());
        QApplication::processEvents();
        EXPECT_TRUE((*retry)->isVisible());
        EXPECT_TRUE(dialog->rect().contains((*retry)->geometry()));
    }
    EXPECT_TRUE(std::ranges::none_of(buttons, [](const auto *button) {
        return button->isVisible() &&
               button->text() == QStringLiteral("Retry download");
    }));

    EXPECT_FALSE(MuggyRinoUpdatesUiFixture::finishRestart(
        updater, Result::VerificationFailed,
        QStringLiteral("The saved download has changed.")));
    EXPECT_EQ(updater.packageStatus(), Status::VerificationFailed);
    EXPECT_FALSE(updater.hasActivePackage());
    EXPECT_EQ(MuggyRinoUpdatesUiFixture::currentDownload(updater), nullptr);
}

TEST(MuggyRinoUpdatesUi, FifthRainbowClickUnlocksOnlyThePreview)
{
    // The logo and preview use the actual About and update widgets.
    AboutHero hero(QStringLiteral("Version 1.0.24"));
    auto *logo = hero.findChild<QToolButton *>(QStringLiteral("muggyAboutRainbow"));
    auto *preview = hero.findChild<QPushButton *>(QStringLiteral("blockedUpdatePreview"));
    ASSERT_NE(logo, nullptr);
    ASSERT_NE(preview, nullptr);
    for (int i = 0; i < 4; ++i)
    {
        logo->click();
        EXPECT_TRUE(preview->isHidden());
    }
    logo->click();
    EXPECT_FALSE(preview->isHidden());

    auto &updater = MuggyRinoUpdater::instance();
    const auto previous = updater.packageStatus();
    preview->click();
    auto *dialog = hero.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    EXPECT_TRUE(dialog->windowTitle().contains(QStringLiteral("Preview")));
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto retry = std::ranges::find_if(buttons, [](const auto *button) {
        return button->text() == QStringLiteral("Retry download");
    });
    ASSERT_NE(retry, buttons.end());
    (*retry)->click();
    EXPECT_EQ(updater.packageStatus(), previous);
}

TEST(MuggyRinoUpdatesUi, InstallerActionWaitsForSignedCheckAndShowsResult)
{
    MuggyRinoUpdater updater;
    QWidget parent;
    MuggyRinoUpdatesUiFixture::offer(
        updater, QUrl(QStringLiteral(
                     "https://github.com/example/MuggyRino/releases/download/"
                     "v1.42.3/MuggyRino-macos-universal.dmg")));
    MuggyRinoUpdatesUiFixture::setProgress(
        updater, MuggyRinoUpdater::PackageStatus::Verifying, 100);
    updater.showDialog(&parent, false);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    dialog->resize(350, dialog->height());
    QApplication::processEvents();

    const auto *progress = dialog->findChild<QProgressBar *>();
    ASSERT_NE(progress, nullptr);
    EXPECT_TRUE(progress->isVisible());
    EXPECT_EQ(progress->maximum(), 0);
    const auto buttons = dialog->findChildren<QPushButton *>();
    const auto openInstaller = [&] {
        return std::ranges::find_if(buttons, [](const auto *button) {
            return button->isVisible() && button->text() == QStringLiteral("Open disk image");
        });
    };
    EXPECT_EQ(openInstaller(), buttons.end());

    MuggyRinoUpdatesUiFixture::showVerified(updater);
    QApplication::processEvents();
    EXPECT_FALSE(progress->isVisible());
    const auto open = openInstaller();
    ASSERT_NE(open, buttons.end());
    EXPECT_TRUE(dialog->rect().contains((*open)->geometry()));
    const auto labels = dialog->findChildren<QLabel *>();
    EXPECT_TRUE(std::ranges::any_of(labels, [](const auto *label) {
        return label->text().contains(QStringLiteral("Verified from MuggyRino’s GitHub build."));
    }));
}

TEST(MuggyRinoUpdatesUi, FailureReportsIdentifyTheCheckAndResult)
{
    const auto download = muggyRinoIssueDetails(MuggyRinoIssue::DownloadBlocked);
    EXPECT_TRUE(download.contains(QStringLiteral("Check · Update download verification")));
    EXPECT_TRUE(download.contains(QStringLiteral("Result · Update blocked")));
    const auto plugin = muggyRinoIssueDetails(MuggyRinoIssue::PlugInReview);
    EXPECT_TRUE(plugin.contains(QStringLiteral("Check · Approved Lua plug-in files")));
    const auto history = muggyRinoIssueDetails(MuggyRinoIssue::HistoryIncomplete);
    EXPECT_TRUE(history.contains(QStringLiteral("Check · Twitch message history")));
    EXPECT_TRUE(history.contains(QStringLiteral("Result · History may be incomplete")));
}

}  // namespace chatterino
