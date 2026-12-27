// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/AppImageLauncher.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryFile>

#include <algorithm>

namespace chatterino::appimage {
namespace {

constexpr auto LAUNCHER_ID = "app.muggyrino.chat.AppImage";
constexpr QByteArrayView IMAGE_PATH_KEY = "X-MuggyRino-AppImage=";

QString verifiedImage(const QString &path)
{
    const QFileInfo fileInfo(path);
    if (path.isEmpty() || !fileInfo.isAbsolute() || !fileInfo.isFile() ||
        !fileInfo.isExecutable())
    {
        return {};
    }
    const auto canonical = fileInfo.canonicalFilePath();
    if (std::ranges::any_of(canonical, [](QChar ch) {
            return ch.unicode() < 0x20 || ch.unicode() == 0x7f;
        }))
    {
        return {};
    }

    QFile file(canonical);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    const auto header = file.read(11);
    if (!header.startsWith("\x7f"
                           "ELF") ||
        header.mid(8) != "AI\x02")
    {
        return {};
    }
    return canonical;
}

QString desktopArgument(QStringView value)
{
    // Desktop entries decode string escapes first, then parse Exec quoting.
    // Percent signs are literal only when doubled in an Exec argument.
    QString argument = QStringLiteral("\"");
    for (const auto ch : value)
    {
        if (QStringView(u"\\\"`$").contains(ch))
        {
            argument += u'\\';
        }
        if (ch == u'%')
        {
            argument += u'%';
        }
        argument += ch;
    }
    argument += u'\"';
    argument.replace(u'\\', QStringLiteral("\\\\"));
    return argument;
}

QByteArray desktopEntry(const QString &path, bool includeOrigin = true)
{
    // Desktop launchers can resolve the first Exec token before expanding %%.
    // Give the shell a fixed command and pass the filename as a separate argument.
    auto bytes = QStringLiteral("[Desktop Entry]\n"
                          "Type=Application\n"
                          "Name=MuggyRino\n"
                          "Comment=Chat on Twitch, YouTube, Kick and TikTok\n"
                          "Exec=/bin/sh -c %1 muggyrino %2\n"
                          "Icon=%3\n"
                          "Terminal=false\n"
                          "Categories=Network;Chat;\n")
        .arg(desktopArgument(u"exec \"$1\""), desktopArgument(path),
             QLatin1StringView(LAUNCHER_ID))
        .toUtf8();
    if (includeOrigin)
    {
        bytes += IMAGE_PATH_KEY;
        bytes += path.toUtf8().toBase64();
        bytes += '\n';
    }
    return bytes;
}

bool exists(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

QString launcherPath(const QString &dataDirectory)
{
    return QDir(dataDirectory).filePath(
        QStringLiteral("applications/app.muggyrino.chat.AppImage.desktop"));
}

QByteArray readLauncher(const QString &entry)
{
    const QFileInfo info(entry);
    if (!info.isFile() || info.isSymLink() || info.size() > 8192)
    {
        return {};
    }
    QFile file(entry);
    return file.open(QIODevice::ReadOnly) ? file.read(8192) : QByteArray{};
}

LauncherStatus statusForContents(const QByteArray &contents, const QString &path)
{
    if (contents == desktopEntry(path) || contents == desktopEntry(path, false))
    {
        return LauncherStatus::Current;
    }
    const auto start = contents.lastIndexOf(IMAGE_PATH_KEY);
    if (start < 0 || !contents.endsWith('\n'))
    {
        return LauncherStatus::AnotherLauncher;
    }
    const auto offset = start + IMAGE_PATH_KEY.size();
    const auto encoded = contents.mid(offset, contents.size() - offset - 1);
    const auto decoded = QByteArray::fromBase64Encoding(
        encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded)
    {
        return LauncherStatus::AnotherLauncher;
    }
    const auto previous = QString::fromUtf8(decoded.decoded);
    return QDir::isAbsolutePath(previous) && desktopEntry(previous) == contents &&
                   !exists(previous)
               ? LauncherStatus::Moved
               : LauncherStatus::AnotherLauncher;
}

bool writeNewFile(const QString &path, const QByteArray &contents)
{
    QTemporaryFile file(path + QStringLiteral(".XXXXXX"));
    if (!file.open() || file.write(contents) != contents.size() ||
        !file.flush())
    {
        return false;
    }
    file.close();
    // The destination lives on the same filesystem. Qt refuses to replace an
    // existing file, including a launcher created while this one was staged.
    if (!file.rename(path))
    {
        return false;
    }
    file.setAutoRemove(false);
    return true;
}

}  // namespace

QString runningImage()
{
#ifdef Q_OS_LINUX
    return verifiedImage(qEnvironmentVariable("APPIMAGE"));
#else
    return {};
#endif
}

LauncherResult addLauncher(const QString &image, const QString &dataDirectory,
                           const QByteArray &icon)
{
    const auto path = verifiedImage(image);
    if (path.isEmpty() || dataDirectory.isEmpty() ||
        !QDir::isAbsolutePath(dataDirectory))
    {
        return LauncherResult::Failed;
    }

    const QDir root(dataDirectory);
    const auto apps = root.filePath(QStringLiteral("applications"));
    const auto icons =
        root.filePath(QStringLiteral("icons/hicolor/256x256/apps"));
    const auto entry = launcherPath(dataDirectory);
    const auto contents = desktopEntry(path);
    if (exists(entry))
    {
        return statusForContents(readLauncher(entry), path) == LauncherStatus::Current
                   ? LauncherResult::AlreadyAdded
                   : LauncherResult::Conflict;
    }
    if (!QDir().mkpath(apps) || !QDir().mkpath(icons))
    {
        return LauncherResult::Failed;
    }

    const auto iconPath = QDir(icons).filePath(QLatin1StringView(LAUNCHER_ID) +
                                               QStringLiteral(".png"));
    if (!exists(iconPath) && (icon.isEmpty() || !writeNewFile(iconPath, icon)))
    {
        return LauncherResult::Failed;
    }
    if (!writeNewFile(entry, contents))
    {
        return exists(entry) ? LauncherResult::Conflict
                             : LauncherResult::Failed;
    }
    return LauncherResult::Added;
}

LauncherStatus launcherStatus(const QString &image, const QString &dataDirectory)
{
    const auto path = verifiedImage(image);
    if (path.isEmpty() || !QDir::isAbsolutePath(dataDirectory))
    {
        return LauncherStatus::Unavailable;
    }
    const auto entry = launcherPath(dataDirectory);
    if (!exists(entry))
    {
        return LauncherStatus::Missing;
    }
    return statusForContents(readLauncher(entry), path);
}

LauncherResult repairLauncher(const QString &image, const QString &dataDirectory)
{
    const auto path = verifiedImage(image);
    if (path.isEmpty() || !QDir::isAbsolutePath(dataDirectory))
    {
        return LauncherResult::Failed;
    }
    const auto entry = launcherPath(dataDirectory);
    QLockFile lock(entry + QStringLiteral(".lock"));
    if (!lock.tryLock(0))
    {
        return LauncherResult::Failed;
    }
    const auto original = readLauncher(entry);
    if (statusForContents(original, path) != LauncherStatus::Moved)
    {
        return LauncherResult::Conflict;
    }
    QSaveFile file(entry);
    const auto replacement = desktopEntry(path);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(replacement) != replacement.size() ||
        readLauncher(entry) != original || !file.commit())
    {
        return LauncherResult::Failed;
    }
    return LauncherResult::Added;
}

}  // namespace chatterino::appimage
