// SPDX-License-Identifier: MIT

#pragma once

#include <pajlada/signals/signal.hpp>
#include <QByteArray>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

#include <optional>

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
};

[[nodiscard]] std::optional<MuggyRinoRelease> parseMuggyRinoRelease(
    const QString &repository, const QJsonObject &response,
    MuggyRinoPackageTarget target);

class MuggyRinoUpdater
{
public:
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

    Status status_ = Status::NotChecked;
    QString detail_;
    std::optional<MuggyRinoRelease> release_;
};

}  // namespace chatterino
