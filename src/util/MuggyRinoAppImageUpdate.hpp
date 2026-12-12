// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>
#include <memory>

namespace chatterino {

class MuggyRinoAppImageUpdate : public QObject
{
public:
    using Progress = std::function<void(qint64 received, qint64 total)>;
    using Finished = std::function<void(const QString &error)>;

    explicit MuggyRinoAppImageUpdate(QObject *parent = nullptr);
    ~MuggyRinoAppImageUpdate() override;

    static QString installerPath();

    bool start(const QUrl &url, QByteArray sha256Hex, qint64 expectedSize,
               Progress progress, Finished finished);
    void cancel();

    // The caller can quit after a successful restart. If relaunch fails after
    // installation, errorString() tells the user how to open the updated copy.
    bool restart();
    const QString &errorString() const;

private:
    void readAvailable();
    void downloadFinished();
    void stop(QString error);

    struct State;
    std::unique_ptr<State> state_;
    QString error_;
};

}  // namespace chatterino
