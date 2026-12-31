// SPDX-License-Identifier: MIT

#include "util/MuggyRinoPackageUpdate.hpp"

#include "singletons/MuggyRinoUpdater.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>

#include <utility>

#ifdef Q_OS_LINUX
#    include <fcntl.h>
#    include <QCoreApplication>
#    include <QFile>
#    include <QProcess>
#    include <QProcessEnvironment>
#    include <QStringList>
#    include <sys/stat.h>
#    include <unistd.h>
#endif

namespace chatterino {
namespace {

constexpr qint64 MAX_PACKAGE_BYTES = 1024 * 1024 * 1024;

bool checkPackageFile(const QString &path, qint64 expected,
                      const QByteArray &digest, QIODevice *copy = nullptr)
{
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.size() != expected ||
        !file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 received = 0;
    while (!file.atEnd())
    {
        const auto chunk = file.read(128 * 1024);
        if (chunk.isEmpty() || chunk.size() > expected - received ||
            (copy && copy->write(chunk) != chunk.size()))
        {
            return false;
        }
        hash.addData(chunk);
        received += chunk.size();
    }
    return file.error() == QFileDevice::NoError && received == expected &&
           hash.result() == digest;
}

#ifdef Q_OS_LINUX
constexpr qsizetype APPIMAGE_HEADER_BYTES = 20;

bool isAppImageHeader(QByteArrayView bytes)
{
    if (bytes.size() < APPIMAGE_HEADER_BYTES ||
        bytes.first(6) != QByteArrayView("\177ELF\2\1", 6) ||
        bytes.sliced(8, 3) != QByteArrayView("AI\x02", 3))
    {
        return false;
    }
#    if defined(Q_PROCESSOR_X86_64)
    constexpr char machine = 0x3e;
#    elif defined(Q_PROCESSOR_ARM_64)
    constexpr char machine = static_cast<char>(0xb7);
#    else
    return false;
#    endif
#    if defined(Q_PROCESSOR_X86_64) || defined(Q_PROCESSOR_ARM_64)
    return bytes[18] == machine && bytes[19] == 0;
#    endif
}

struct Origin {
    QString path;
    QString mount;
    struct stat file{};
    struct stat directory{};
};

bool sameObject(const struct stat &left, const struct stat &right)
{
    return left.st_dev == right.st_dev && left.st_ino == right.st_ino &&
           left.st_uid == right.st_uid && left.st_gid == right.st_gid &&
           left.st_mode == right.st_mode;
}

bool sameImage(const struct stat &left, const struct stat &right)
{
    return sameObject(left, right) && left.st_size == right.st_size &&
           left.st_mtim.tv_sec == right.st_mtim.tv_sec &&
           left.st_mtim.tv_nsec == right.st_mtim.tv_nsec &&
           left.st_ctim.tv_sec == right.st_ctim.tv_sec &&
           left.st_ctim.tv_nsec == right.st_ctim.tv_nsec;
}

bool trustedAncestors(QDir directory, uid_t user)
{
    while (!directory.isRoot())
    {
        if (!directory.cdUp())
        {
            return false;
        }
        const auto path = QFile::encodeName(directory.absolutePath());
        struct stat parent{};
        if (lstat(path.constData(), &parent) != 0 || !S_ISDIR(parent.st_mode) ||
            (parent.st_uid != 0 && parent.st_uid != user) ||
            ((parent.st_mode & (S_IWGRP | S_IWOTH)) &&
             !(parent.st_mode & S_ISVTX)))
        {
            return false;
        }
    }
    return true;
}

Origin currentOrigin()
{
    const auto user = getuid();
    if (user == 0 || geteuid() != user || getegid() != getgid())
    {
        return {};
    }

    const QFileInfo image(qEnvironmentVariable("APPIMAGE"));
    const QFileInfo mount(qEnvironmentVariable("APPDIR"));
    const auto mountPath = mount.canonicalFilePath();
    const auto executable =
        QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    const auto path = image.canonicalFilePath();
    if (path.isEmpty() || !image.isAbsolute() || path != image.filePath() ||
        mountPath.isEmpty() || !mount.isAbsolute() ||
        executable != mountPath + QStringLiteral("/usr/bin/MuggyRino"))
    {
        return {};
    }

    const auto dir = QFile::encodeName(image.absolutePath());
    struct stat directory{};
    if (lstat(dir.constData(), &directory) != 0 ||
        !S_ISDIR(directory.st_mode) || directory.st_uid != user ||
        (directory.st_mode & (S_IWGRP | S_IWOTH)) ||
        access(dir.constData(), W_OK | X_OK) != 0 ||
        !trustedAncestors(image.dir(), user))
    {
        return {};
    }

    const auto filename = QFile::encodeName(path);
    struct stat file{};
    if (lstat(filename.constData(), &file) != 0 || !S_ISREG(file.st_mode) ||
        file.st_uid != user || file.st_nlink != 1 ||
        !(file.st_mode & S_IXUSR) ||
        (file.st_mode & (S_ISUID | S_ISGID | S_IWGRP | S_IWOTH)))
    {
        return {};
    }

    const auto fd = open(filename.constData(),
                         O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
    {
        return {};
    }
    QFile installed;
    if (!installed.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
    {
        close(fd);
        return {};
    }
    struct stat opened{};
    if (fstat(fd, &opened) != 0 || !sameImage(opened, file) ||
        !isAppImageHeader(installed.read(APPIMAGE_HEADER_BYTES)))
    {
        return {};
    }
    return {path, mountPath, file, directory};
}

bool sameOrigin(const Origin &original)
{
    const auto now = currentOrigin();
    return now.path == original.path && now.mount == original.mount &&
           sameImage(now.file, original.file) &&
           sameObject(now.directory, original.directory);
}

#endif

bool allowedUrl(const QUrl &url, bool initial)
{
    using namespace Qt::StringLiterals;
    if (!url.isValid() || url.isRelative() || url.scheme() != u"https"_s ||
        !url.userInfo().isEmpty() || url.port(443) != 443 || url.hasFragment())
    {
        return false;
    }
    if (url.host() == u"github.com"_s)
    {
        const auto &repository = muggyRinoReleaseRepository();
        return !repository.isEmpty() &&
               url.path().startsWith(
                   u'/' + repository + u"/releases/download/"_s,
                   Qt::CaseInsensitive);
    }
    return !initial &&
           (url.host() == u"release-assets.githubusercontent.com"_s ||
            url.host() == u"objects.githubusercontent.com"_s);
}

bool validDigest(QByteArrayView digest)
{
    if (digest.size() != 64)
    {
        return false;
    }
    for (char digit : digest)
    {
        if (!((digit >= '0' && digit <= '9') ||
              (digit >= 'a' && digit <= 'f') || (digit >= 'A' && digit <= 'F')))
        {
            return false;
        }
    }
    return true;
}

#ifdef Q_OS_LINUX
QProcessEnvironment restartEnvironment(const QString &mount)
{
    auto environment = QProcessEnvironment::systemEnvironment();
    for (auto key : {"APPIMAGE", "APPDIR", "ARGV0", "OWD"})
    {
        environment.remove(QString::fromLatin1(key));
    }
    const auto isInsideMount = [&mount](const QString &path) {
        return path == mount || path.startsWith(mount + u'/');
    };

    using namespace Qt::StringLiterals;
    if (QFileInfo(mount).fileName().startsWith(u"appimage_extracted_"_s))
    {
        environment.insert(u"APPIMAGE_EXTRACT_AND_RUN"_s, u"1"_s);
    }
    for (const auto &key : {u"LD_LIBRARY_PATH"_s, u"QT_PLUGIN_PATH"_s,
                            u"QT_QPA_PLATFORM_PLUGIN_PATH"_s})
    {
        if (!environment.contains(key))
        {
            continue;
        }
        auto paths = environment.value(key).split(u':', Qt::SkipEmptyParts);
        paths.removeIf(isInsideMount);
        if (paths.empty())
        {
            environment.remove(key);
        }
        else
        {
            environment.insert(key, paths.join(u':'));
        }
    }
    return environment;
}

bool launchReplacement(const Origin &origin)
{
    // Use the original process start time to avoid waiting for a reused PID.
    // Restarting also works if the old process is temporarily a zombie.
    constexpr auto waitForExit = R"sh(
pid=$1
shift
read_start() {
    IFS= read -r info < "/proc/$pid/stat" || return 1
    set -- ${info##*) }
    [ "$#" -ge 20 ] && [ "$1" != Z ] && printf '%s' "${20}"
}
expected=$1
shift
attempt=0
while [ "$(read_start 2>/dev/null)" = "$expected" ]; do
    [ "$attempt" -lt 120 ] || exit 1
    attempt=$((attempt + 1))
    /bin/sleep 1
done
exec "$@"
)sh";

    QFile selfStat(QStringLiteral("/proc/self/stat"));
    if (!selfStat.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const auto processStat = selfStat.readLine();
    const auto afterComm = processStat.lastIndexOf(") ");
    if (afterComm < 0)
    {
        return false;
    }
    const auto fields =
        processStat.sliced(afterComm + 2).simplified().split(' ');
    if (fields.size() < 20)
    {
        return false;
    }
    bool startTimeValid = false;
    fields[19].toULongLong(&startTimeValid);
    if (!startTimeValid)
    {
        return false;
    }

    QStringList args{QStringLiteral("-c"),
                     QString::fromLatin1(waitForExit),
                     QStringLiteral("muggyrino-restart"),
                     QString::number(QCoreApplication::applicationPid()),
                     QString::fromLatin1(fields[19]),
                     origin.path};
    const auto originalArguments = QCoreApplication::arguments();
    for (const auto &arg :
         {QStringLiteral("--safe-mode"), QStringLiteral("--use-old-scaling"),
          QStringLiteral("--verbose")})
    {
        if (originalArguments.contains(arg))
        {
            args.append(arg);
        }
    }

    auto cwd = qEnvironmentVariable("OWD");
    if (!QDir::isAbsolutePath(cwd) || !QFileInfo(cwd).isDir() ||
        cwd == origin.mount || cwd.startsWith(origin.mount + u'/'))
    {
        cwd = QDir::homePath();
    }
    QProcess helper;
    helper.setProgram(QStringLiteral("/bin/sh"));
    helper.setArguments(args);
    helper.setWorkingDirectory(cwd);
    helper.setProcessEnvironment(restartEnvironment(origin.mount));
    return helper.startDetached();
}

#endif

}  // namespace

struct MuggyRinoPackageUpdate::State {
#ifdef Q_OS_LINUX
    Origin origin;
#endif
    QNetworkAccessManager network;
    QTimer deadline;
    QPointer<QNetworkReply> reply;
    std::unique_ptr<QTemporaryDir> downloadDirectory;
    QString downloadPath;
    std::unique_ptr<QSaveFile> file;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QByteArray digest;
    QByteArray prefix;
    qint64 expected = 0;
    qint64 received = 0;
    int redirects = 0;
    bool replaceAppImage = false;
    bool ready = false;
    Progress progress;
    Finished finished;
};

MuggyRinoPackageUpdate::MuggyRinoPackageUpdate(QObject *parent)
    : QObject(parent)
    , state_(std::make_unique<State>())
{
    this->state_->deadline.setSingleShot(true);
    connect(&this->state_->deadline, &QTimer::timeout, this, [this] {
        this->stop(tr("The update download timed out."));
    });
}

MuggyRinoPackageUpdate::~MuggyRinoPackageUpdate()
{
    this->cancel();
}

bool MuggyRinoPackageUpdate::replacesAppImage() const
{
    return this->state_->replaceAppImage;
}

QString MuggyRinoPackageUpdate::downloadedPath() const
{
    return this->state_->ready ? this->state_->downloadPath : QString{};
}

bool MuggyRinoPackageUpdate::verifyPreparedFile() const
{
    const auto &state = *this->state_;
    return state.ready &&
           checkPackageFile(state.downloadPath, state.expected, state.digest);
}

void MuggyRinoPackageUpdate::keepDownload()
{
    if (this->state_->downloadDirectory)
    {
        this->state_->downloadDirectory->setAutoRemove(false);
    }
}

bool MuggyRinoPackageUpdate::start(const QUrl &url, QByteArray sha256Hex,
                                  qint64 expectedSize, Progress progress,
                                  Finished finished)
{
    if (this->state_->reply || this->state_->ready)
    {
        this->error_ = tr("An update is already prepared or downloading.");
        return false;
    }
    const auto name = url.fileName();
    if (!allowedUrl(url, true) || !validDigest(sha256Hex) || expectedSize <= 0 ||
        expectedSize > MAX_PACKAGE_BYTES ||
        !name.startsWith(QLatin1StringView("MuggyRino-")) ||
        name.contains(u'/') || name.contains(u'\\'))
    {
        this->error_ = tr("This release is missing verified package details.");
        return false;
    }

    bool replaceAppImage = false;
    auto downloadRoot = QDir::tempPath();
#ifdef Q_OS_LINUX
    auto origin = name.endsWith(QLatin1StringView(".AppImage"))
                      ? currentOrigin()
                      : Origin{};
    replaceAppImage = !origin.path.isEmpty();
    if (replaceAppImage)
    {
        downloadRoot = QFileInfo(origin.path).absolutePath();
    }
#endif
    auto directory = std::make_unique<QTemporaryDir>(
        QDir(downloadRoot).filePath(replaceAppImage
                                        ? QStringLiteral(".MuggyRino-update-XXXXXX")
                                        : QStringLiteral("MuggyRino-update-XXXXXX")));
    if (!directory->isValid())
    {
        this->error_ = tr("MuggyRino could not create a download folder.");
        return false;
    }
    const auto destination = directory->filePath(name);

    auto output = std::make_unique<QSaveFile>(destination);
    output->setDirectWriteFallback(false);
    if (!output->open(QIODevice::WriteOnly))
    {
        this->error_ = tr("Could not prepare the update download. %1")
                           .arg(output->errorString());
        return false;
    }

    auto &state = *this->state_;
    this->error_.clear();
#ifdef Q_OS_LINUX
    state.origin = std::move(origin);
#endif
    state.replaceAppImage = replaceAppImage;
    state.downloadDirectory = std::move(directory);
    state.downloadPath = destination;
    state.file = std::move(output);
    state.digest = QByteArray::fromHex(sha256Hex);
    state.hash.reset();
    state.prefix.clear();
    state.expected = expectedSize;
    state.received = 0;
    state.redirects = 0;
    state.progress = std::move(progress);
    state.finished = std::move(finished);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,
                         QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,
                         QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,
                         QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::AlwaysNetwork);
    request.setRawHeader("User-Agent", "MuggyRino");
    request.setRawHeader("Accept-Encoding", "identity");
    request.setTransferTimeout(30000);
    state.reply = state.network.get(request);
    state.reply->setReadBufferSize(256 * 1024);
    connect(state.reply, &QNetworkReply::readyRead, this,
            &MuggyRinoPackageUpdate::readAvailable);
    connect(state.reply, &QNetworkReply::finished, this,
            &MuggyRinoPackageUpdate::downloadFinished);
    connect(state.reply, &QNetworkReply::redirected, this,
            [this](const QUrl &destination) {
                auto &state = *this->state_;
                if (++state.redirects > 5 || !allowedUrl(destination, false))
                {
                    this->stop(tr("The download redirected to an unexpected address."),
                               Failure::Verification);
                    return;
                }
                state.reply->redirectAllowed();
            });
    state.deadline.start(15 * 60 * 1000);
    return true;
}

void MuggyRinoPackageUpdate::readAvailable()
{
    auto &state = *this->state_;
    if (!state.reply)
    {
        return;
    }
    if (state.reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
            .toInt() != 200)
    {
        while (state.reply->bytesAvailable() > 0 &&
               !state.reply->read(64 * 1024).isEmpty())
        {
        }
        return;
    }
    while (state.reply->bytesAvailable() > 0)
    {
        auto bytes = state.reply->read(64 * 1024);
        if (bytes.isEmpty())
        {
            this->stop(tr("The download could not be read."));
            return;
        }
        if (bytes.size() > state.expected - state.received)
        {
            this->stop(tr("The download exceeded the expected package size."),
                       Failure::Verification);
            return;
        }
#ifdef Q_OS_LINUX
        if (state.replaceAppImage && state.prefix.size() < APPIMAGE_HEADER_BYTES)
        {
            state.prefix.append(bytes.first(qMin<qsizetype>(
                bytes.size(), APPIMAGE_HEADER_BYTES - state.prefix.size())));
            if (state.prefix.size() == APPIMAGE_HEADER_BYTES &&
                !isAppImageHeader(state.prefix))
            {
                this->stop(tr("The download has an unexpected AppImage format."),
                           Failure::Verification);
                return;
            }
        }
#endif
        if (state.file->write(bytes) != bytes.size())
        {
            this->stop(tr("Could not write the update. %1")
                           .arg(state.file->errorString()));
            return;
        }
        state.hash.addData(bytes);
        state.received += bytes.size();
    }
    if (state.progress)
    {
        auto progress = state.progress;
        progress(state.received, state.expected);
    }
}

void MuggyRinoPackageUpdate::downloadFinished()
{
    QPointer<MuggyRinoPackageUpdate> guard(this);
    const auto reply = this->state_->reply;
    this->readAvailable();
    if (!guard || !reply || this->state_->reply != reply)
    {
        return;
    }
    auto &state = *this->state_;
    if (state.reply->error() != QNetworkReply::NoError ||
        state.reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
                .toInt() != 200)
    {
        this->stop(tr("The update download did not complete. %1")
                       .arg(state.reply->errorString()));
        return;
    }
    if (state.received != state.expected || state.hash.result() != state.digest)
    {
        this->stop(tr("The download did not match the release checksum and size."),
                   Failure::Verification);
        return;
    }
#ifdef Q_OS_LINUX
    if (state.replaceAppImage &&
        (state.prefix.size() != APPIMAGE_HEADER_BYTES ||
         !sameOrigin(state.origin)))
    {
        this->stop(tr("The AppImage could not be verified for replacement."),
                   Failure::Verification);
        return;
    }
#endif
    const bool saved = state.file->commit();
    const auto error = state.file->errorString();
    state.file.reset();
    if (!saved)
    {
        this->stop(tr("Could not save the downloaded package. %1").arg(error));
        return;
    }
    state.ready = true;
    this->stop({});
}

void MuggyRinoPackageUpdate::stop(QString error, Failure failure)
{
    auto &state = *this->state_;
    state.deadline.stop();
    if (state.reply)
    {
        disconnect(state.reply, nullptr, this, nullptr);
        state.reply->abort();
        state.reply->deleteLater();
        state.reply = nullptr;
    }
    if (!state.ready)
    {
        if (state.file)
        {
            state.file->cancelWriting();
            state.file.reset();
        }
        state.downloadDirectory.reset();
        state.downloadPath.clear();
    }
    this->error_ = error;
    state.progress = nullptr;
    auto finished = std::move(state.finished);
    if (finished)
    {
        finished(error, failure);
    }
}

void MuggyRinoPackageUpdate::cancel()
{
    this->state_->finished = nullptr;
    this->state_->ready = false;
    this->stop({});
}

MuggyRinoPackageUpdate::InstallAttempt MuggyRinoPackageUpdate::installAppImage(
    const QString &download, qint64 size, const QByteArray &digest,
    const QString &destination, const std::function<bool()> &originMatches)
{
    const auto originError =
        tr("The running AppImage could not be verified. Check its location and "
           "permissions before retrying.");
    const auto retryIfDownloadIsValid = [&](QString error) -> InstallAttempt {
        if (!checkPackageFile(download, size, digest))
        {
            return {RestartResult::VerificationFailed,
                    tr("The saved download is missing or has changed. Download "
                       "it again.")};
        }
        return {RestartResult::RetryableFailure, std::move(error)};
    };

    if (!originMatches())
    {
        return retryIfDownloadIsValid(originError);
    }

    QSaveFile replacement(destination);
    replacement.setDirectWriteFallback(false);
    if (!replacement.open(QIODevice::WriteOnly) ||
        !replacement.setPermissions(QFileInfo(destination).permissions()) ||
        !checkPackageFile(download, size, digest, &replacement))
    {
        // The copy can fail on either side. Keep the staged download only
        // when it still passes an independent check.
        return retryIfDownloadIsValid(
            tr("Could not write the replacement AppImage. %1")
                .arg(replacement.errorString()));
    }
    if (!originMatches())
    {
        return {RestartResult::RetryableFailure, originError};
    }
    if (!replacement.commit())
    {
        return {RestartResult::RetryableFailure,
                tr("Could not install the update. %1")
                    .arg(replacement.errorString())};
    }
    return {RestartResult::Installed, {}};
}

MuggyRinoPackageUpdate::RestartResult MuggyRinoPackageUpdate::restart()
{
#ifdef Q_OS_LINUX
    auto &state = *this->state_;
    if (!state.ready || !state.replaceAppImage)
    {
        this->error_ = tr("Download the update before restarting.");
        return RestartResult::Failed;
    }
    auto attempt = installAppImage(state.downloadPath, state.expected,
                                   state.digest, state.origin.path, [&state] {
                                       return sameOrigin(state.origin);
                                   });
    if (attempt.result != RestartResult::Installed)
    {
        if (attempt.result == RestartResult::VerificationFailed)
        {
            this->cancel();
        }
        this->error_ = std::move(attempt.message);
        return attempt.result;
    }

    state.ready = false;
    if (!launchReplacement(state.origin))
    {
        this->error_ = tr(
            "The update is installed. Quit MuggyRino and reopen the AppImage.");
        return RestartResult::Installed;
    }
    this->error_.clear();
    return RestartResult::Scheduled;
#else
    this->error_ = tr("In-app AppImage installation is available on Linux.");
    return RestartResult::Failed;
#endif
}

const QString &MuggyRinoPackageUpdate::errorString() const
{
    return this->error_;
}

}  // namespace chatterino
