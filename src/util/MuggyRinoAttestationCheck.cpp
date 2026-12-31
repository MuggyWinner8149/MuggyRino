// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/MuggyRinoAttestationCheck.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>

#include <utility>

namespace chatterino {
namespace {

constexpr qsizetype MAX_VERIFIER_OUTPUT = 256 * 1024;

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
    static const QRegularExpression tag(QStringLiteral(
        R"(\Arefs/tags/v([0-9]+\.[0-9]+\.[0-9]+)\z)"));
    return tag.match(certificate.value(QStringLiteral("sourceRepositoryRef")).toString()).captured(1);
}

}  // namespace

MuggyRinoAttestationCheck::Result MuggyRinoAttestationCheck::classifyFailure(
    const QByteArray &errors)
{
    const auto text = errors.trimmed().toLower();
    if (text.contains("no attestations found") ||
        (text.contains("http 404:") && text.contains("/attestations/")))
    {
        return {Outcome::NoRecord, {},
                QStringLiteral("No signed MuggyRino build record was found for this file.")};
    }
    if (text.startsWith("unknown flag") || text.startsWith("unknown command"))
    {
        return {Outcome::Unavailable, {},
                QStringLiteral("Update GitHub CLI to check signed build records.")};
    }
    // An error starting the verifier or fetching its inputs isn't a verdict
    // about the package. The caller must still verify it before installing.
    static const QRegularExpression temporaryHttp(
        QStringLiteral(R"(\bhttp (?:403|429|5[0-9]{2})\b)"));
    if (text.contains("initializing verifier") ||
        text.contains("initialize verifier") ||
        text.contains("initializing sigstore verifier") ||
        text.contains("initialize sigstore verifier") ||
        text.contains("sigstore verifier initialization") ||
        text.contains("no such host") || text.contains("connection refused") ||
        text.contains("connection reset") ||
        text.contains("network is unreachable") ||
        text.contains("i/o timeout") ||
        text.contains("tls handshake timeout") || text.contains("rate limit") ||
        temporaryHttp.match(QString::fromUtf8(text)).hasMatch())
    {
        return {Outcome::Retryable,
                {},
                QStringLiteral("The signed build record couldn’t be checked. "
                               "Try again when GitHub is reachable.")};
    }
    return {Outcome::Rejected, {},
            QStringLiteral("The signed build record failed verification.")};
}

MuggyRinoAttestationCheck::MuggyRinoAttestationCheck()
{
    this->deadline_.setSingleShot(true);
    QObject::connect(
        &this->deadline_, &QTimer::timeout, &this->process_, [this] {
            this->finish(
                {Outcome::Retryable,
                 {},
                 QStringLiteral("The signed build record check timed out.")});
        });
    QObject::connect(&this->process_, &QProcess::readyReadStandardOutput,
                     &this->process_, [this] { this->readOutput(); });
    QObject::connect(&this->process_, &QProcess::readyReadStandardError,
                     &this->process_, [this] { this->readOutput(); });
    QObject::connect(&this->process_, &QProcess::errorOccurred, &this->process_,
                     [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
        {
            this->finish({Outcome::Retryable,
                          {},
                          QStringLiteral("GitHub CLI couldn’t start. Install "
                                         "or update it and try again.")});
        }
    });
    QObject::connect(&this->process_, &QProcess::finished, &this->process_,
                     [this](int code, QProcess::ExitStatus exit) {
        this->readOutput();
        if (!this->finished_)
        {
            return;
        }
        if (exit == QProcess::NormalExit && code == 0)
        {
            const auto records = QJsonDocument::fromJson(this->output_).array();
            for (const auto &record : records)
            {
                const auto version = verifiedReleaseVersion(record.toObject());
                if (!version.isEmpty() &&
                    (this->expectedVersion_.isEmpty() || version == this->expectedVersion_))
                {
                    this->finish({Outcome::Verified, version, {}});
                    return;
                }
            }
            this->finish({Outcome::Rejected, {},
                          QStringLiteral("The signed record did not identify the expected MuggyRino release.")});
            return;
        }
        if (exit != QProcess::NormalExit)
        {
            this->finish(
                {Outcome::Retryable,
                 {},
                 QStringLiteral(
                     "GitHub CLI stopped before finishing the signed check.")});
            return;
        }
        this->finish(classifyFailure(this->errors_));
    });
}

MuggyRinoAttestationCheck::~MuggyRinoAttestationCheck()
{
    this->finished_ = {};
    if (this->process_.state() != QProcess::NotRunning)
    {
        this->process_.kill();
        this->process_.waitForFinished(1000);
    }
}

bool MuggyRinoAttestationCheck::verifierAvailable()
{
    return !findVerifier().isEmpty();
}

void MuggyRinoAttestationCheck::start(const QString &filePath,
                                      const QString &repository,
                                      const QString &expectedVersion,
                                      Finished finished)
{
    if (this->process_.state() != QProcess::NotRunning)
    {
        finished({Outcome::Retryable,
                  {},
                  QStringLiteral(
                      "A signed build record check is already running.")});
        return;
    }
    this->finished_ = std::move(finished);
    const auto executable = findVerifier();
    if (executable.isEmpty())
    {
        this->finish({Outcome::Unavailable, {},
                      QStringLiteral("Install GitHub CLI to check signed build records.")});
        return;
    }
    const QFileInfo file(filePath);
    const auto path = file.canonicalFilePath();
    if (!this->configuration_.isValid() || path.isEmpty() || !file.isFile() || !file.isReadable())
    {
        this->finish(
            {Outcome::Retryable,
             {},
             QStringLiteral(
                 "MuggyRino couldn’t read the package for verification.")});
        return;
    }

    this->expectedVersion_ = expectedVersion;
    this->output_.clear();
    this->errors_.clear();
    // Public attestation lookup uses an isolated GitHub CLI profile.
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto *key : {"GH_TOKEN", "GITHUB_TOKEN", "GH_ENTERPRISE_TOKEN",
                            "GITHUB_ENTERPRISE_TOKEN", "GH_DEBUG"})
    {
        env.remove(QString::fromLatin1(key));
    }
    env.insert(QStringLiteral("GH_CONFIG_DIR"), this->configuration_.path());
    env.insert(QStringLiteral("GH_HOST"), QStringLiteral("github.com"));
    env.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
    env.insert(QStringLiteral("GH_NO_UPDATE_NOTIFIER"), QStringLiteral("1"));
    this->process_.setProcessEnvironment(env);

    const auto identity = QStringLiteral(
        R"(^https://github\.com/%1/\.github/workflows/build\.yml@refs/tags/v%2$)")
                              .arg(QRegularExpression::escape(repository),
                                   expectedVersion.isEmpty()
                                       ? QStringLiteral(R"([0-9]+\.[0-9]+\.[0-9]+)")
                                       : QRegularExpression::escape(expectedVersion));
    this->deadline_.start(120000);
    this->process_.start(executable,
        {QStringLiteral("attestation"), QStringLiteral("verify"),
         QStringLiteral("--hostname"), QStringLiteral("github.com"),
         QStringLiteral("--repo"), repository,
         QStringLiteral("--cert-identity-regex"), identity,
         QStringLiteral("--deny-self-hosted-runners"),
         QStringLiteral("--format"), QStringLiteral("json"),
         QStringLiteral("--"), path});
}

void MuggyRinoAttestationCheck::readOutput()
{
    const auto output = this->process_.readAllStandardOutput();
    const auto errors = this->process_.readAllStandardError();
    if (!this->finished_)
    {
        return;
    }
    if (this->output_.size() + this->errors_.size() + output.size() + errors.size() >
        MAX_VERIFIER_OUTPUT)
    {
        this->finish({Outcome::Retryable,
                      {},
                      QStringLiteral(
                          "The signed build record response was too large.")});
        return;
    }
    this->output_.append(output);
    this->errors_.append(errors);
}

void MuggyRinoAttestationCheck::finish(Result result)
{
    this->deadline_.stop();
    auto finished = std::exchange(this->finished_, Finished{});
    if (this->process_.state() != QProcess::NotRunning)
    {
        this->process_.kill();
    }
    if (finished)
    {
        finished(std::move(result));
    }
}

}  // namespace chatterino
