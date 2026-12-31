// SPDX-License-Identifier: MIT

#pragma once

#include "util/MuggyRinoAttestationCheck.hpp"
#include "util/MuggyRinoPackageUpdate.hpp"

#include <pajlada/signals/signal.hpp>
#include <QByteArray>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

#include <memory>
#include <optional>

class QDialog;
class QJsonObject;
class QWidget;

namespace chatterino {

enum class MuggyRinoPackageTarget {
    MacUniversal,
    WindowsX64,
    WindowsArm64,
    WindowsX64Portable,
    WindowsArm64Portable,
    LinuxX64,
    LinuxArm64,
    LinuxManaged,
    Unsupported,
};

struct MuggyRinoRelease {
    QVersionNumber version;
    QUrl releasePage;
    QString notes;
    QUrl downloadUrl;
    QByteArray downloadSha256;
    qint64 downloadSize = 0;
    bool isMacPreview = false;
};

[[nodiscard]] const QString &muggyRinoReleaseRepository();

[[nodiscard]] std::optional<MuggyRinoRelease> parseMuggyRinoRelease(
    const QString &repository, const QJsonObject &response,
    MuggyRinoPackageTarget target);

class MuggyRinoUpdater
{
public:
    enum class PackageStatus {
        Idle,
        Downloading,
        Verifying,
        VerificationPaused,
        Ready,
        InstallPaused,
        Restarting,
        NeedsRelaunch,
        Failed,
        VerificationFailed,
    };

    MuggyRinoUpdater();
    ~MuggyRinoUpdater();
    static MuggyRinoUpdater &instance();

    [[nodiscard]] bool isConfigured() const;
    [[nodiscard]] bool isChecking() const;
    [[nodiscard]] bool hasCompatibleDownload() const;
    [[nodiscard]] QString statusSummary() const;
    [[nodiscard]] QString availableVersion() const;
    [[nodiscard]] QString releaseNotes() const;
    [[nodiscard]] QUrl releasePage() const;
    [[nodiscard]] QUrl downloadUrl() const;
    [[nodiscard]] QByteArray downloadSha256() const;
    [[nodiscard]] qint64 downloadSize() const;
    [[nodiscard]] bool isMacPreview() const;
    [[nodiscard]] bool canDownloadPackage() const;
    [[nodiscard]] bool hasActivePackage() const;
    [[nodiscard]] bool canRestartToApply() const;
    [[nodiscard]] PackageStatus packageStatus() const;
    [[nodiscard]] int downloadPercent() const;
    [[nodiscard]] QString packageMessage() const;
    [[nodiscard]] QString signedCheckMessage() const;
    [[nodiscard]] bool canRetrySignedCheck() const;
    [[nodiscard]] bool signedRecordWasRejected() const;
    [[nodiscard]] QString indicatorText() const;
    [[nodiscard]] QString indicatorTooltip() const;
    void downloadPackage();
    void retrySignedCheck();
    void cancelPackage();
    void openDownloadedPackage();
    bool restartToApply();
    void check();
    void showDialog(QWidget *parent, bool checkNow);

    pajlada::Signals::NoArgSignal changed;

private:
    friend struct MuggyRinoUpdatesUiFixture;

    enum class Status {
        NotChecked,
        Checking,
        Current,
        Available,
        Failed,
    };

    void setStatus(Status status, QString detail);
    void verifyDownloadedPackage();
    void finishSignedCheck(MuggyRinoAttestationCheck::Result result,
                           bool retryRequired);
    void resetSignedCheck();
    bool finishRestart(MuggyRinoPackageUpdate::RestartResult result,
                       QString error);

    enum class SignedCheck { NotChecked, Verified, Unavailable, Rejected };

    Status status_ = Status::NotChecked;
    PackageStatus packageStatus_ = PackageStatus::Idle;
    QString detail_;
    QString packageMessage_;
    SignedCheck signedCheck_ = SignedCheck::NotChecked;
    QString signedCheckMessage_;
    int downloadPercent_ = 0;
    std::optional<MuggyRinoRelease> release_;
    std::unique_ptr<MuggyRinoPackageUpdate> package_;
    std::unique_ptr<MuggyRinoAttestationCheck> attestation_;
    QPointer<QDialog> dialog_;
};

}  // namespace chatterino
