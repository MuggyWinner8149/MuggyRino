// SPDX-License-Identifier: MIT

#include "singletons/MuggyRinoUpdater.hpp"

#include "common/Modes.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/Version.hpp"
#include "util/MuggyRinoPackageUpdate.hpp"
#include "util/MuggyRinoAttestationCheck.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSysInfo>

#ifndef MUGGYRINO_UPDATE_REPOSITORY
#    define MUGGYRINO_UPDATE_REPOSITORY ""
#endif

namespace {

using chatterino::MuggyRinoPackageTarget;
using namespace Qt::StringLiterals;

bool isReleaseRepository(const QString &repository)
{
    static const QRegularExpression repositoryName(
        u"\\A[A-Za-z0-9][A-Za-z0-9-]{0,38}/MuggyRino\\z"_s,
        QRegularExpression::CaseInsensitiveOption);
    return repositoryName.match(repository).hasMatch();
}

}  // namespace

namespace chatterino {

const QString &muggyRinoReleaseRepository()
{
    static const auto repository = [] {
        const auto configured =
            QString::fromLatin1(MUGGYRINO_UPDATE_REPOSITORY);
        if (configured.isEmpty())
        {
            return u"MuggyWinner8149/MuggyRino"_s;
        }
        // Release builds may target a different MuggyRino repository at build
        // time. A release response cannot change this destination.
        return isReleaseRepository(configured) ? configured : QString{};
    }();
    return repository;
}

}  // namespace chatterino

namespace {

QVersionNumber stableVersion(const QString &tag)
{
    static const QRegularExpression pattern(QStringLiteral(
        R"(\Av?(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\z)"));
    const auto parsed = pattern.match(tag);
    if (!parsed.hasMatch())
    {
        return {};
    }
    return {parsed.captured(1).toInt(), parsed.captured(2).toInt(),
            parsed.captured(3).toInt()};
}

QString packageName(MuggyRinoPackageTarget target)
{
    switch (target)
    {
        case MuggyRinoPackageTarget::MacUniversal:
            return u"MuggyRino-macos-universal.dmg"_s;
        case MuggyRinoPackageTarget::WindowsX64:
            return u"MuggyRino-windows-x64-setup.exe"_s;
        case MuggyRinoPackageTarget::WindowsArm64:
            return u"MuggyRino-windows-arm64-setup.exe"_s;
        case MuggyRinoPackageTarget::WindowsX64Portable:
            return u"MuggyRino-windows-x64-portable.zip"_s;
        case MuggyRinoPackageTarget::WindowsArm64Portable:
            return u"MuggyRino-windows-arm64-portable.zip"_s;
        case MuggyRinoPackageTarget::LinuxX64:
            return u"MuggyRino-linux-x86_64.AppImage"_s;
        case MuggyRinoPackageTarget::LinuxArm64:
            return u"MuggyRino-linux-aarch64.AppImage"_s;
        case MuggyRinoPackageTarget::LinuxManaged:
        case MuggyRinoPackageTarget::Unsupported:
            return {};
    }
    return {};
}

MuggyRinoPackageTarget installedPackageTarget()
{
#if defined(Q_OS_MACOS)
    return MuggyRinoPackageTarget::MacUniversal;
#elif defined(Q_OS_WIN)
    const auto architecture = QSysInfo::buildCpuArchitecture();
    const auto applicationDir = QDir(QCoreApplication::applicationDirPath());
    const bool portable =
        chatterino::Modes::instance().isPortable ||
        QFileInfo::exists(applicationDir.filePath(u"portable"_s));
    if (architecture == u"x86_64"_s)
    {
        return portable ? MuggyRinoPackageTarget::WindowsX64Portable
                        : MuggyRinoPackageTarget::WindowsX64;
    }
    if (architecture == u"arm64"_s || architecture == u"aarch64"_s)
    {
        return portable ? MuggyRinoPackageTarget::WindowsArm64Portable
                        : MuggyRinoPackageTarget::WindowsArm64;
    }
#elif defined(Q_OS_LINUX)
    if (chatterino::Modes::instance().isExternallyPackaged ||
        chatterino::Version::instance().isFlatpak())
    {
        return MuggyRinoPackageTarget::LinuxManaged;
    }
    const auto architecture = QSysInfo::buildCpuArchitecture();
    if (architecture == u"x86_64"_s)
    {
        return MuggyRinoPackageTarget::LinuxX64;
    }
    if (architecture == u"arm64"_s || architecture == u"aarch64"_s)
    {
        return MuggyRinoPackageTarget::LinuxArm64;
    }
#endif
    return MuggyRinoPackageTarget::Unsupported;
}

QByteArray checksumFromAsset(const QJsonObject &asset)
{
    static const QRegularExpression sha256(u"\\Asha256:([0-9a-fA-F]{64})\\z"_s);
    const auto match = sha256.match(asset.value(u"digest"_s).toString());
    return match.hasMatch() ? match.captured(1).toLatin1().toLower()
                            : QByteArray{};
}

}  // namespace

namespace chatterino {

std::optional<MuggyRinoRelease> parseMuggyRinoRelease(
    const QString &repository, const QJsonObject &response,
    MuggyRinoPackageTarget target)
{
    const auto tag = response.value(u"tag_name"_s).toString();
    const auto version = stableVersion(tag);
    const auto draft = response.value(u"draft"_s);
    const auto prerelease = response.value(u"prerelease"_s);
    if (!isReleaseRepository(repository) || version.isNull() ||
        !draft.isBool() || draft.toBool() || !prerelease.isBool() ||
        prerelease.toBool())
    {
        return std::nullopt;
    }

    MuggyRinoRelease release;
    release.version = version;
    release.releasePage =
        QUrl(u"https://github.com/%1/releases/tag/%2"_s.arg(repository, tag));
    release.notes = response.value(u"body"_s).toString().left(16000);

    const auto name = packageName(target);
    if (name.isEmpty())
    {
        return release;
    }

    const auto assets = response.value(u"assets"_s).toArray();
    const auto selectAsset = [&](const QString &expected) {
        for (const auto &value : assets)
        {
            const auto asset = value.toObject();
            const auto size = asset.value(u"size"_s).toInteger();
            if (asset.value(u"name"_s).toString() != expected ||
                asset.value(u"state"_s).toString() != u"uploaded"_s || size <= 0)
            {
                continue;
            }

            // Build the URL from the trusted repository, version and asset name.
            release.downloadUrl =
                QUrl(u"https://github.com/%1/releases/download/%2/%3"_s.arg(
                    repository, tag, expected));
            release.downloadSha256 = checksumFromAsset(asset);
            release.downloadSize = size;
            return true;
        }
        return false;
    };
    if (!selectAsset(name) && target == MuggyRinoPackageTarget::MacUniversal)
    {
        release.isMacPreview =
            selectAsset(u"MuggyRino-macos-universal-preview.dmg"_s);
    }
    return release;
}

MuggyRinoUpdater::MuggyRinoUpdater() = default;
MuggyRinoUpdater::~MuggyRinoUpdater() = default;

MuggyRinoUpdater &MuggyRinoUpdater::instance()
{
    static MuggyRinoUpdater instance;
    return instance;
}

bool MuggyRinoUpdater::isConfigured() const
{
    return !muggyRinoReleaseRepository().isEmpty();
}

bool MuggyRinoUpdater::isChecking() const
{
    return this->status_ == Status::Checking;
}

bool MuggyRinoUpdater::hasCompatibleDownload() const
{
    return this->release_ && !this->release_->downloadUrl.isEmpty();
}

QString MuggyRinoUpdater::availableVersion() const
{
    return this->release_ ? this->release_->version.toString() : QString{};
}

QString MuggyRinoUpdater::releaseNotes() const
{
    return this->release_ ? this->release_->notes : QString{};
}

QUrl MuggyRinoUpdater::releasePage() const
{
    return this->release_ ? this->release_->releasePage : QUrl{};
}

QUrl MuggyRinoUpdater::downloadUrl() const
{
    return this->release_ ? this->release_->downloadUrl : QUrl{};
}

QByteArray MuggyRinoUpdater::downloadSha256() const
{
    return this->release_ ? this->release_->downloadSha256 : QByteArray{};
}

qint64 MuggyRinoUpdater::downloadSize() const
{
    return this->release_ ? this->release_->downloadSize : 0;
}

bool MuggyRinoUpdater::isMacPreview() const
{
    return this->release_ && this->release_->isMacPreview;
}

bool MuggyRinoUpdater::canDownloadPackage() const
{
    return this->hasCompatibleDownload() && !this->downloadSha256().isEmpty() &&
           this->downloadSize() > 0;
}

bool MuggyRinoUpdater::hasActivePackage() const
{
    return this->packageStatus_ == PackageStatus::Downloading ||
           this->packageStatus_ == PackageStatus::Verifying ||
           this->packageStatus_ == PackageStatus::VerificationPaused ||
           this->packageStatus_ == PackageStatus::Ready ||
           this->packageStatus_ == PackageStatus::InstallPaused ||
           this->packageStatus_ == PackageStatus::Restarting ||
           this->packageStatus_ == PackageStatus::NeedsRelaunch;
}

bool MuggyRinoUpdater::canRestartToApply() const
{
    return this->package_ && this->package_->replacesAppImage();
}

MuggyRinoUpdater::PackageStatus MuggyRinoUpdater::packageStatus() const
{
    return this->packageStatus_;
}

int MuggyRinoUpdater::downloadPercent() const
{
    return this->downloadPercent_;
}

QString MuggyRinoUpdater::packageMessage() const
{
    return this->packageMessage_;
}

QString MuggyRinoUpdater::signedCheckMessage() const
{
    return this->signedCheckMessage_;
}

bool MuggyRinoUpdater::canRetrySignedCheck() const
{
    return this->package_ &&
           (this->packageStatus_ == PackageStatus::VerificationPaused ||
            (this->packageStatus_ == PackageStatus::Ready &&
             this->signedCheck_ == SignedCheck::Unavailable));
}

bool MuggyRinoUpdater::signedRecordWasRejected() const
{
    return this->signedCheck_ == SignedCheck::Rejected;
}

QString MuggyRinoUpdater::indicatorText() const
{
    switch (this->packageStatus_)
    {
        case PackageStatus::Downloading:
            return u"%1%"_s.arg(this->downloadPercent_);
        case PackageStatus::Verifying:
            return u"Checking build record…"_s;
        case PackageStatus::VerificationPaused:
            return u"Retry verification"_s;
        case PackageStatus::Ready:
            return this->canRestartToApply() ? u"Restart"_s : u"Update ready"_s;
        case PackageStatus::InstallPaused:
            return u"Retry install"_s;
        case PackageStatus::Restarting:
            return u"Restarting…"_s;
        case PackageStatus::NeedsRelaunch:
            return u"Reopen MuggyRino"_s;
        case PackageStatus::Failed:
            return u"Retry update"_s;
        case PackageStatus::VerificationFailed:
            return u"Update blocked"_s;
        case PackageStatus::Idle:
            return this->isMacPreview() ? u"Mac preview"_s : u"Update"_s;
    }
    return {};
}

QString MuggyRinoUpdater::indicatorTooltip() const
{
    auto text = this->indicatorText();
    if (this->packageStatus_ == PackageStatus::Downloading)
    {
        text = u"Downloading update: %1%"_s.arg(this->downloadPercent_);
    }
    return u"%1\nTarget version: %2"_s.arg(text, this->availableVersion());
}

void MuggyRinoUpdater::downloadPackage()
{
    if (this->hasActivePackage() || this->isChecking() ||
        !this->canDownloadPackage())
    {
        return;
    }
    if (!this->package_)
    {
        this->package_ = std::make_unique<MuggyRinoPackageUpdate>();
    }
    this->downloadPercent_ = 0;
    this->resetSignedCheck();
    this->packageMessage_.clear();
    this->packageStatus_ = PackageStatus::Downloading;
    const bool started = this->package_->start(
        this->downloadUrl(), this->downloadSha256(), this->downloadSize(),
        [this](qint64 received, qint64 total) {
            // The last percent is reserved for checksum and size verification.
            const auto percent = qMin(99, int(received * 100 / total));
            if (percent != this->downloadPercent_)
            {
                this->downloadPercent_ = percent;
                this->changed.invoke();
            }
        },
        [this](const QString &error, MuggyRinoPackageUpdate::Failure failure) {
            if (error.isEmpty())
            {
                this->downloadPercent_ = 100;
                this->verifyDownloadedPackage();
                return;
            }
            this->packageMessage_ = error;
            this->packageStatus_ =
                failure == MuggyRinoPackageUpdate::Failure::Verification
                    ? PackageStatus::VerificationFailed : PackageStatus::Failed;
            this->changed.invoke();
        });
    if (!started)
    {
        this->packageStatus_ = PackageStatus::Failed;
        this->packageMessage_ = this->package_->errorString();
    }
    this->changed.invoke();
}

void MuggyRinoUpdater::resetSignedCheck()
{
    this->attestation_.reset();
    this->signedCheck_ = SignedCheck::NotChecked;
    this->signedCheckMessage_.clear();
}

void MuggyRinoUpdater::verifyDownloadedPackage()
{
    if (!this->package_ || this->package_->downloadedPath().isEmpty())
    {
        return;
    }
    const bool retryRequired =
        this->packageStatus_ == PackageStatus::VerificationPaused;
    const auto downloadedPath = this->package_->downloadedPath();
    const QFileInfo downloaded(downloadedPath);
    if (!downloaded.exists() || !downloaded.isFile() || downloaded.isSymLink())
    {
        this->finishSignedCheck(
            {MuggyRinoAttestationCheck::Outcome::Rejected,
             {},
             u"The saved download is missing or has changed. Download it again."_s},
            retryRequired);
        return;
    }
    this->signedCheck_ = SignedCheck::NotChecked;
    this->signedCheckMessage_.clear();
    this->packageMessage_.clear();
    this->packageStatus_ = PackageStatus::Verifying;
    if (!this->attestation_)
    {
        this->attestation_ = std::make_unique<MuggyRinoAttestationCheck>();
    }
    this->changed.invoke();
    if (this->packageStatus_ != PackageStatus::Verifying)
    {
        return;
    }
    this->attestation_->start(
        downloadedPath, muggyRinoReleaseRepository(), this->availableVersion(),
        [this, retryRequired](MuggyRinoAttestationCheck::Result result) {
            this->finishSignedCheck(std::move(result), retryRequired);
        });
}

void MuggyRinoUpdater::finishSignedCheck(
    MuggyRinoAttestationCheck::Result result, bool retryRequired)
{
    using Outcome = MuggyRinoAttestationCheck::Outcome;
    if (result.outcome == Outcome::Rejected)
    {
        this->signedCheck_ = SignedCheck::Rejected;
        this->package_.reset();
        this->packageMessage_ = std::move(result.message);
        this->packageStatus_ = PackageStatus::VerificationFailed;
    }
    else if (result.outcome == Outcome::Retryable ||
             (retryRequired && result.outcome != Outcome::Verified))
    {
        this->signedCheck_ = SignedCheck::Unavailable;
        this->packageStatus_ = PackageStatus::VerificationPaused;
        this->packageMessage_ =
            u"The download is saved. %1"_s.arg(result.message);
    }
    else
    {
        this->packageStatus_ = PackageStatus::Ready;
        this->packageMessage_.clear();
        if (result.outcome == Outcome::Verified)
        {
            this->signedCheck_ = SignedCheck::Verified;
            this->signedCheckMessage_ =
                u"Verified from MuggyRino’s GitHub build."_s;
        }
        else
        {
            this->signedCheck_ = SignedCheck::Unavailable;
            this->signedCheckMessage_ =
                u"Download checksum matched. %1"_s.arg(result.message);
        }
    }
    this->changed.invoke();
}

void MuggyRinoUpdater::retrySignedCheck()
{
    if (this->canRetrySignedCheck())
    {
        this->verifyDownloadedPackage();
    }
}

void MuggyRinoUpdater::cancelPackage()
{
    this->resetSignedCheck();
    this->package_.reset();
    this->packageStatus_ = PackageStatus::Idle;
    this->downloadPercent_ = 0;
    this->packageMessage_.clear();
    this->changed.invoke();
}

void MuggyRinoUpdater::openDownloadedPackage()
{
    if (this->packageStatus_ != PackageStatus::Ready || !this->package_ ||
        this->canRestartToApply())
    {
        return;
    }
    const QFileInfo package(this->package_->downloadedPath());
    if (!this->package_->verifyPreparedFile())
    {
        this->resetSignedCheck();
        this->package_.reset();
        this->packageStatus_ = PackageStatus::VerificationFailed;
        this->packageMessage_ = u"The saved download is missing or has changed. Download it again."_s;
        this->changed.invoke();
        return;
    }
    const auto extension = package.suffix();
    const auto path = extension == u"zip"_s || extension == u"AppImage"_s
                          ? package.absolutePath()
                          : package.absoluteFilePath();
    if (!saveWorkspaceBeforeUpdate())
    {
        qWarning("Could not save the optional MuggyRino workspace snapshot.");
    }
    if (QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
    {
        this->package_->keepDownload();
        this->packageMessage_.clear();
    }
    else
    {
        this->packageMessage_ =
            u"MuggyRino could not open the download. Find the file in %1."_s.arg(
                package.absolutePath());
    }
    this->changed.invoke();
}

bool MuggyRinoUpdater::restartToApply()
{
    if ((this->packageStatus_ != PackageStatus::Ready &&
         this->packageStatus_ != PackageStatus::InstallPaused) ||
        !this->canRestartToApply())
    {
        return false;
    }
    if (!saveWorkspaceBeforeUpdate())
    {
        qWarning("Could not save the optional MuggyRino workspace snapshot.");
    }
    const auto result = this->package_->restart();
    return this->finishRestart(result, this->package_->errorString());
}

bool MuggyRinoUpdater::finishRestart(
    MuggyRinoPackageUpdate::RestartResult result, QString error)
{
    using Result = MuggyRinoPackageUpdate::RestartResult;
    this->packageMessage_ = std::move(error);
    switch (result)
    {
        case Result::RetryableFailure:
            this->packageStatus_ = PackageStatus::InstallPaused;
            this->packageMessage_.prepend(u"The download is saved. "_s);
            break;
        case Result::VerificationFailed:
            this->resetSignedCheck();
            this->package_.reset();
            this->packageStatus_ = PackageStatus::VerificationFailed;
            break;
        case Result::Failed:
            this->packageStatus_ = PackageStatus::Failed;
            break;
        case Result::Installed:
            this->packageStatus_ = PackageStatus::NeedsRelaunch;
            break;
        case Result::Scheduled:
            this->packageStatus_ = PackageStatus::Restarting;
            break;
    }
    this->changed.invoke();
    return result == Result::Scheduled;
}

QString MuggyRinoUpdater::statusSummary() const
{
    if (!this->isConfigured())
    {
        return u"This build has no MuggyRino release feed configured."_s;
    }
    return this->detail_.isEmpty()
               ? u"Choose Check for updates to look for a stable release."_s
               : this->detail_;
}

void MuggyRinoUpdater::setStatus(Status status, QString detail)
{
    this->status_ = status;
    this->detail_ = std::move(detail);
    this->changed.invoke();
}

void MuggyRinoUpdater::check()
{
    if (!this->isConfigured() || this->isChecking() || this->hasActivePackage())
    {
        return;
    }

    this->packageStatus_ = PackageStatus::Idle;
    this->resetSignedCheck();
    this->packageMessage_.clear();
    this->setStatus(Status::Checking, u"Checking for MuggyRino releases…"_s);
    const QUrl endpoint(
        u"https://api.github.com/repos/%1/releases/latest"_s.arg(
            muggyRinoReleaseRepository()));
    NetworkRequest(endpoint)
        .caller(QCoreApplication::instance())
        .followRedirects(false)
        .timeout(10000)
        .maximumResponseSize(1024 * 1024)
        .header("Accept", "application/vnd.github+json")
        .header("X-GitHub-Api-Version", "2026-03-10")
        .header("User-Agent", "MuggyRino")
        .attribute(QNetworkRequest::CookieLoadControlAttribute,
                   QNetworkRequest::Manual)
        .attribute(QNetworkRequest::CookieSaveControlAttribute,
                   QNetworkRequest::Manual)
        .attribute(QNetworkRequest::AuthenticationReuseAttribute,
                   QNetworkRequest::Manual)
        .onSuccess([this](const NetworkResult &result) {
            const auto target = installedPackageTarget();
            auto release = parseMuggyRinoRelease(muggyRinoReleaseRepository(),
                                                 result.parseJson(), target);
            const auto current = stableVersion(Version::instance().version());
            if (result.status() != 200 || !release || current.isNull())
            {
                this->setStatus(
                    Status::Failed,
                    u"The update source did not return a valid stable MuggyRino release."_s);
                return;
            }
            if (QVersionNumber::compare(release->version, current) <= 0)
            {
                this->release_.reset();
                this->setStatus(Status::Current, u"You're up to date."_s);
                return;
            }

            this->release_ = std::move(release);
            auto summary =
                u"MuggyRino %1 is available."_s.arg(this->availableVersion());
            if (target == MuggyRinoPackageTarget::LinuxManaged)
            {
                summary += u" Check your package manager for updates."_s;
            }
            else if (this->isMacPreview())
            {
                summary += u" The Mac download is a preview and installs manually."_s;
            }
            else if (!this->hasCompatibleDownload())
            {
                summary += u" This release has no package for your build."_s;
            }
            this->setStatus(Status::Available, std::move(summary));
        })
        .onError([this](const NetworkResult &result) {
            if (result.status() == 404)
            {
                this->release_.reset();
            }
            this->setStatus(
                Status::Failed,
                result.status() == 404
                    ? u"No public stable release was found in the configured MuggyRino repository."_s
                    : u"Couldn't check for MuggyRino updates. Try again later."_s);
        })
        .execute();
}

}  // namespace chatterino
