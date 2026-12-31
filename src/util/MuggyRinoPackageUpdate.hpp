// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>
#include <memory>

namespace chatterino {

class MuggyRinoPackageUpdate : public QObject
{
public:
    using Progress = std::function<void(qint64 received, qint64 total)>;
    enum class Failure { Other, Verification };
    using Finished = std::function<void(const QString &error, Failure failure)>;
    enum class RestartResult {
        Failed,
        RetryableFailure,
        VerificationFailed,
        Installed,
        Scheduled,
    };

    explicit MuggyRinoPackageUpdate(QObject *parent = nullptr);
    ~MuggyRinoPackageUpdate() override;

    bool start(const QUrl &url, QByteArray sha256Hex, qint64 expectedSize,
               Progress progress, Finished finished);
    void cancel();

    bool replacesAppImage() const;
    QString downloadedPath() const;
    bool verifyPreparedFile() const;
    void keepDownload();

    RestartResult restart();
    const QString &errorString() const;

private:
    friend struct MuggyRinoUpdatesUiFixture;

    struct InstallAttempt {
        RestartResult result;
        QString message;
    };

    static InstallAttempt installAppImage(
        const QString &download, qint64 size, const QByteArray &digest,
        const QString &destination, const std::function<bool()> &originMatches);

    void readAvailable();
    void downloadFinished();
    void stop(QString error, Failure failure = Failure::Other);

    struct State;
    std::unique_ptr<State> state_;
    QString error_;
};

}  // namespace chatterino
