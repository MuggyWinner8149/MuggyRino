// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QProcess>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>

namespace chatterino {

class MuggyRinoAttestationCheck
{
public:
    enum class Outcome { Verified, NoRecord, Unavailable, Retryable, Rejected };
    struct Result {
        Outcome outcome;
        QString version;
        QString message;
    };
    using Finished = std::function<void(Result)>;

    MuggyRinoAttestationCheck();
    ~MuggyRinoAttestationCheck();
    MuggyRinoAttestationCheck(const MuggyRinoAttestationCheck &) = delete;
    MuggyRinoAttestationCheck &operator=(const MuggyRinoAttestationCheck &) = delete;

    static bool verifierAvailable();
    void start(const QString &filePath, const QString &repository,
               const QString &expectedVersion, Finished finished);

private:
    friend struct MuggyRinoUpdatesUiFixture;
    static Result classifyFailure(const QByteArray &errors);
    void readOutput();
    void finish(Result result);

    QTemporaryDir configuration_;
    QProcess process_;
    QTimer deadline_;
    QByteArray output_;
    QByteArray errors_;
    QString expectedVersion_;
    Finished finished_;
};

}  // namespace chatterino
