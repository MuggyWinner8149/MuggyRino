// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/MuggyRinoReleaseCheck.hpp"

#include "singletons/MuggyRinoUpdater.hpp"

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

namespace chatterino {
namespace {

constexpr qsizetype MAX_VERIFIER_OUTPUT = 256 * 1024;
constexpr int VERIFICATION_DEADLINE_MS = 120000;

QString findVerifier()
{
#if defined(Q_OS_MACOS)
    const auto installed = QStandardPaths::findExecutable(
        QStringLiteral("gh"), {QStringLiteral("/opt/homebrew/bin"),
                               QStringLiteral("/usr/local/bin")});
    if (!installed.isEmpty())
    {
        return installed;
    }
#elif defined(Q_OS_WIN)
    const auto programFiles = qEnvironmentVariable("ProgramFiles");
    if (!programFiles.isEmpty())
    {
        const auto installed = QStandardPaths::findExecutable(
            QStringLiteral("gh.exe"),
            {QDir(programFiles).filePath(QStringLiteral("GitHub CLI"))});
        if (!installed.isEmpty())
        {
            return installed;
        }
    }
#endif
    return QStandardPaths::findExecutable(QStringLiteral("gh"));
}

QString verifiedReleaseVersion(const QJsonObject &verification)
{
    const auto result = verification.value(QStringLiteral("verificationResult")).toObject();
    const auto signature = result.value(QStringLiteral("signature")).toObject();
    const auto certificate = signature.value(QStringLiteral("certificate")).toObject();
    const auto ref = certificate.value(QStringLiteral("sourceRepositoryRef")).toString();
    static const QRegularExpression tag(QStringLiteral(
        R"(\Arefs/tags/v([0-9]+\.[0-9]+\.[0-9]+)\z)"));
    return tag.match(ref).captured(1);
}

class ReleaseCheck final : public QDialog
{
public:
    explicit ReleaseCheck(QWidget *parent)
        : QDialog(parent)
        , repository_(muggyRinoReleaseRepository().isEmpty()
                          ? QStringLiteral("MuggyWinner8149/MuggyRino")
                          : muggyRinoReleaseRepository())
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(QStringLiteral("Verify MuggyRino installer"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);

        auto *heading = this->label(QStringLiteral("Check an installer’s origin"));
        auto font = heading->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() + 4);
        heading->setFont(font);
        layout->addWidget(heading);
        layout->addWidget(this->label(QStringLiteral(
            "Choose a downloaded MuggyRino package to check it against a signed GitHub release build record.")));

        this->choose_ = new QPushButton(QStringLiteral("Choose installer…"), this);
        this->choose_->setAutoDefault(false);
        layout->addWidget(this->choose_);

        this->file_ = this->label({});
        this->file_->hide();
        this->file_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(this->file_);
        this->status_ = this->label({});
        this->status_->setObjectName(QStringLiteral("installerVerificationStatus"));
        layout->addWidget(this->status_);

        this->progress_ = new QProgressBar(this);
        this->progress_->setRange(0, 0);
        this->progress_->setAccessibleName(QStringLiteral("Checking the signed build record"));
        this->progress_->hide();
        layout->addWidget(this->progress_);

        this->installCli_ = new QPushButton(QStringLiteral("Get GitHub CLI…"), this);
        this->installCli_->setAutoDefault(false);
        layout->addWidget(this->installCli_);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        buttons->button(QDialogButtonBox::Close)->setDefault(true);
        layout->addWidget(buttons);

        QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QObject::connect(this->installCli_, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://cli.github.com/")));
        });
        QObject::connect(this->choose_, &QPushButton::clicked, this, [this] {
            this->chooseInstaller();
        });

        this->timer_.setSingleShot(true);
        QObject::connect(&this->timer_, &QTimer::timeout, this, [this] {
            this->abortWithMessage(QStringLiteral(
                "Verification timed out. Check your connection and try again."));
        });
        QObject::connect(&this->verifier_, &QProcess::readyReadStandardOutput,
                         this, [this] { this->readOutput(); });
        QObject::connect(&this->verifier_, &QProcess::readyReadStandardError,
                         this, [this] { this->readOutput(); });
        QObject::connect(&this->verifier_, &QProcess::finished, this,
                         [this](int code, QProcess::ExitStatus exit) {
            this->verificationFinished(code, exit);
        });
        QObject::connect(&this->verifier_, &QProcess::errorOccurred,
                         this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
            {
                this->setBusy(false);
                this->status_->setText(QStringLiteral(
                    "GitHub CLI couldn’t start. Install or update it, then try again."));
                this->installCli_->show();
            }
        });

        const bool available = !findVerifier().isEmpty();
        this->installCli_->setVisible(!available);
        this->status_->setText(
            available ? QStringLiteral("Ready to verify a package.")
                      : QStringLiteral("Install GitHub CLI to check signed build records, then choose the installer here."));
        this->resize(460, this->sizeHint().height());
    }

    ~ReleaseCheck() override
    {
        this->verifier_.disconnect(this);
        if (this->verifier_.state() != QProcess::NotRunning)
        {
            this->verifier_.kill();
            this->verifier_.waitForFinished(1000);
        }
    }

private:
    QLabel *label(const QString &text)
    {
        auto *item = new QLabel(text, this);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setMinimumWidth(0);
        return item;
    }

    void setBusy(bool busy)
    {
        if (!busy)
        {
            this->timer_.stop();
        }
        this->choose_->setEnabled(!busy);
        this->progress_->setVisible(busy);
    }

    void chooseInstaller()
    {
        if (this->verifier_.state() != QProcess::NotRunning)
        {
            return;
        }
        const auto executable = findVerifier();
        this->installCli_->setVisible(executable.isEmpty());
        if (executable.isEmpty())
        {
            this->status_->setText(QStringLiteral(
                "Install GitHub CLI first, then choose the installer again."));
            return;
        }
        const auto selected = QFileDialog::getOpenFileName(
            this, QStringLiteral("Choose MuggyRino installer"),
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
            QStringLiteral("MuggyRino packages (*.dmg *.exe *.zip *.AppImage);;All files (*)"));
        if (selected.isEmpty())
        {
            return;
        }
        const QFileInfo file(selected);
        const auto path = file.canonicalFilePath();
        if (path.isEmpty() || !file.isFile() || !file.isReadable())
        {
            this->status_->setText(QStringLiteral("Choose a readable package file."));
            return;
        }
        if (!this->verifierConfig_.isValid())
        {
            this->status_->setText(QStringLiteral("MuggyRino couldn’t prepare verification. Try opening this window again."));
            return;
        }
        this->file_->setText(file.fileName());
        this->file_->show();
        this->status_->setText(QStringLiteral("Checking the signed build record…"));
        this->output_.clear();
        this->errors_.clear();
        this->interrupted_ = false;
        this->setBusy(true);

        // Public attestation lookup uses an isolated GitHub CLI profile.
        auto env = QProcessEnvironment::systemEnvironment();
        for (const auto *key : {"GH_TOKEN", "GITHUB_TOKEN", "GH_ENTERPRISE_TOKEN",
                                "GITHUB_ENTERPRISE_TOKEN", "GH_DEBUG"})
        {
            env.remove(QString::fromLatin1(key));
        }
        env.insert(QStringLiteral("GH_CONFIG_DIR"), this->verifierConfig_.path());
        env.insert(QStringLiteral("GH_HOST"), QStringLiteral("github.com"));
        env.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
        env.insert(QStringLiteral("GH_NO_UPDATE_NOTIFIER"), QStringLiteral("1"));
        this->verifier_.setProcessEnvironment(env);
        const auto identity = QStringLiteral(
            R"(^https://github\.com/%1/\.github/workflows/build\.yml@refs/tags/v[0-9]+\.[0-9]+\.[0-9]+$)")
                                  .arg(QRegularExpression::escape(this->repository_));
        this->timer_.start(VERIFICATION_DEADLINE_MS);
        this->verifier_.start(
            executable,
            {QStringLiteral("attestation"), QStringLiteral("verify"),
             QStringLiteral("--hostname"), QStringLiteral("github.com"),
             QStringLiteral("--repo"), this->repository_,
             QStringLiteral("--cert-identity-regex"), identity,
             QStringLiteral("--deny-self-hosted-runners"),
             QStringLiteral("--format"), QStringLiteral("json"),
             QStringLiteral("--"), path});
    }

    void readOutput()
    {
        this->output_.append(this->verifier_.readAllStandardOutput());
        this->errors_.append(this->verifier_.readAllStandardError());
        if (this->output_.size() + this->errors_.size() > MAX_VERIFIER_OUTPUT)
        {
            this->abortWithMessage(QStringLiteral("MuggyRino couldn’t read the verifier’s response. Try again."));
        }
    }

    void abortWithMessage(const QString &message)
    {
        if (this->interrupted_)
        {
            return;
        }
        this->interrupted_ = true;
        this->verifier_.kill();
        this->status_->setText(message);
    }

    void verificationFinished(int code, QProcess::ExitStatus exit)
    {
        this->readOutput();
        this->setBusy(false);
        if (this->interrupted_)
        {
            return;
        }
        const auto records = QJsonDocument::fromJson(this->output_).array();
        if (exit == QProcess::NormalExit && code == 0 && !records.isEmpty() &&
            records.first().toObject().value(QStringLiteral("verificationResult")).isObject())
        {
            const auto version = verifiedReleaseVersion(records.first().toObject());
            this->status_->setText(
                version.isEmpty()
                    ? QStringLiteral("Verified · This installer matches a signed MuggyRino release build.")
                    : QStringLiteral("Verified · This installer matches the signed MuggyRino %1 release build.")
                          .arg(version));
            return;
        }
        const bool missingRecord = this->errors_.contains("no attestations found") ||
                                   (this->errors_.contains("HTTP 404:") &&
                                    this->errors_.contains("/attestations/"));
        this->status_->setText(
            missingRecord
                ? QStringLiteral("No signed MuggyRino build record was found for this file.")
                : QStringLiteral("MuggyRino couldn’t verify this installer. Check your connection and GitHub CLI version, then try again."));
    }

    const QString repository_;
    QTemporaryDir verifierConfig_;
    QProcess verifier_;
    QTimer timer_;
    QByteArray output_;
    QByteArray errors_;
    bool interrupted_ = false;
    QLabel *file_ = nullptr;
    QLabel *status_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *choose_ = nullptr;
    QPushButton *installCli_ = nullptr;
};

}  // namespace

void showMuggyRinoReleaseCheck(QWidget *parent)
{
    auto *window = new ReleaseCheck(parent);
    window->open();
}

}  // namespace chatterino
