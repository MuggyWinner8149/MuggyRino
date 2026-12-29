// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/MuggyRinoSetupSupport.hpp"

#include "common/Literals.hpp"
#include "common/Modes.hpp"
#include "common/Version.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/AppImageLauncher.hpp"
#include "widgets/Window.hpp"
#include "widgets/dialogs/AppImageSetupDialog.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/dialogs/TestDriveDialog.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"
#include "widgets/layout/FlowLayout.hpp"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>
#include <QVBoxLayout>
#include <QVersionNumber>

namespace chatterino {
namespace {

using namespace literals;

constexpr auto DOWNLOADS = u"https://muggywinner8149.github.io/MuggyRino/";
constexpr auto RELEASES = u"https://github.com/MuggyWinner8149/MuggyRino/releases/latest";
constexpr auto SETUP_HIGHLIGHTS_VERSION = u"1.0.33";
constexpr auto UI_FIXES_VERSION = u"1.0.35";

QLabel *label(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QStringSetting &seenVersion()
{
    static QStringSetting setting{"/muggyrino/welcome/lastSeenVersion", {}};
    return setting;
}

QDialog *dialogFor(QWidget *parent, const QString &title, const QString &key)
{
    if (auto *existing = parent->findChild<QDialog *>(key, Qt::FindDirectChildrenOnly))
    {
        existing->raise();
        existing->activateWindow();
        return nullptr;
    }
    auto *dialog = new QDialog(parent);
    dialog->setObjectName(key);
    dialog->setWindowTitle(title);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto *theme = getTheme();
    auto palette = theme->palette;
    palette.setColor(QPalette::Window, theme->window.background);
    palette.setColor(QPalette::WindowText, theme->window.text);
    dialog->setPalette(palette);
    return dialog;
}

void addClose(QDialog *dialog, QVBoxLayout *layout)
{
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(close);
}

}  // namespace

void showMuggyRinoInstallHelp(QWidget *parent)
{
    auto *dialog = dialogFor(parent, u"Fix my install"_s, u"MuggyRinoInstallHelp"_s);
    if (!dialog)
    {
        return;
    }
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(label(
        u"MuggyRino %1 · %2"_s.arg(Version::instance().version(),
                                  QSysInfo::currentCpuArchitecture()), dialog));
    auto *details = label({}, dialog);
    layout->addWidget(details);
    auto *actions = new FlowLayout(FlowLayout::Options{0, 8, 8});
    layout->addLayout(actions);
    auto *status = label({}, dialog);
    status->hide();

    const auto openFolder = [status](const QString &folder) {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
        {
            status->setText(u"Couldn’t open the folder. Find it at %1"_s.arg(folder));
            status->show();
        }
    };
    auto *location = new QPushButton(u"Show app folder"_s, dialog);
    actions->addWidget(location);
    QObject::connect(location, &QPushButton::clicked, dialog, [openFolder] {
        openFolder(QCoreApplication::applicationDirPath());
    });

#ifdef Q_OS_MACOS
    const auto executablePath =
        QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    const auto candidateBundle =
        QDir(QCoreApplication::applicationDirPath() + u"/../.."_s).canonicalPath();
    const auto bundlePath = candidateBundle.endsWith(u".app")
                                ? candidateBundle
                                : QCoreApplication::applicationDirPath();
    const auto containingFolder = candidateBundle.endsWith(u".app")
                                      ? QFileInfo(candidateBundle).absolutePath()
                                      : QCoreApplication::applicationDirPath();
    QObject::disconnect(location, nullptr, dialog, nullptr);
    QObject::connect(location, &QPushButton::clicked, dialog,
                     [openFolder, containingFolder] {
        openFolder(containingFolder);
    });
    auto *applications = new QPushButton(u"Open Applications"_s, dialog);
    actions->addWidget(applications);
    QObject::connect(applications, &QPushButton::clicked, dialog, [openFolder] {
        openFolder(u"/Applications"_s);
    });
    QString instructions;
    if (executablePath.startsWith(u"/Volumes/") ||
        executablePath.contains(u"/AppTranslocation/"))
    {
        instructions =
            u"This copy is running from a disk image or a temporary location. Install the app in Applications, then open it from there."_s;
    }
    else
    {
        instructions =
            u"After replacing MuggyRino from a verified disk image, reopen the app from Applications and check its version in Settings → About."_s;
    }
    details->setText(u"Running from %1\n\n%2"_s.arg(bundlePath, instructions));
#elif defined(Q_OS_WIN)
    details->setText(Modes::instance().isPortable
                         ? u"This copy is portable. Use the Portable ZIP for this architecture when updating."_s
                         : u"This copy uses Windows Setup. Use Setup for this architecture when updating."_s);
#elif defined(Q_OS_LINUX)
    if (const auto image = appimage::runningImage(); !image.isEmpty())
    {
        const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        using enum appimage::LauncherStatus;
        switch (appimage::launcherStatus(image, data))
        {
            case Moved:
                details->setText(u"Your app menu shortcut points to a folder this AppImage moved from."_s);
                break;
            case Current:
                details->setText(u"Your app menu shortcut points to this AppImage."_s);
                break;
            case AnotherLauncher:
                details->setText(u"Your app menu has a different MuggyRino shortcut. You can keep opening this AppImage directly."_s);
                break;
            case Missing:
                details->setText(u"Open AppImage setup to add this file to your app menu."_s);
                break;
            case Unavailable:
                details->setText(u"The AppImage is running. The app menu folder is unavailable."_s);
                break;
        }
        auto *setup = new QPushButton(u"AppImage setup…"_s, dialog);
        actions->addWidget(setup);
        QObject::connect(setup, &QPushButton::clicked, dialog, [dialog] {
            auto *parent = dialog->parentWidget();
            dialog->accept();
            showAppImageSetup(parent);
        });
        QObject::disconnect(location, nullptr, dialog, nullptr);
        QObject::connect(location, &QPushButton::clicked, dialog, [image, openFolder] {
            openFolder(QFileInfo(image).absolutePath());
        });
    }
    else
    {
        details->setText(u"This is a Linux package. Use the tool that installed it to apply updates."_s);
    }
#else
    details->setText(u"See the download page for packages and supported systems."_s);
#endif
    auto *download = new QPushButton(u"Open downloads"_s, dialog);
    actions->addWidget(download);
    QObject::connect(download, &QPushButton::clicked, dialog, [] {
        QDesktopServices::openUrl(QUrl(QStringView(DOWNLOADS).toString()));
    });

    layout->addWidget(status);
    addClose(dialog, layout);
    dialog->resize(475, dialog->sizeHint().height());
    dialog->show();
}

void showMuggyRinoWhatsNew(Window *window)
{
    auto *dialog = dialogFor(window, u"What’s new in MuggyRino"_s, u"MuggyRinoWhatsNew"_s);
    if (!dialog)
    {
        return;
    }
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(label(u"Version %1"_s.arg(Version::instance().version()), dialog));
    if (Version::instance().version() == QStringView(SETUP_HIGHLIGHTS_VERSION))
    {
        layout->addWidget(label(u"Test a theme, badge sizes, and scrolling in a sample workspace."_s, dialog));
        auto *test = new QPushButton(u"Try Test Drive"_s, dialog);
        layout->addWidget(test, 0, Qt::AlignLeft);
        QObject::connect(test, &QPushButton::clicked, dialog, [dialog, window] {
            dialog->accept();
            showTestDrive(window);
        });
        layout->addWidget(label(u"Choose which communities can show badges beside names in chat."_s, dialog));
        auto *badges = new QPushButton(u"Badge sources"_s, dialog);
        layout->addWidget(badges, 0, Qt::AlignLeft);
        QObject::connect(badges, &QPushButton::clicked, dialog, [dialog] {
            dialog->accept();
            SettingsDialog::showDialog(SettingsDialogPreference::VisibleBadges);
        });
    }
    else if (Version::instance().version() == QStringView(UI_FIXES_VERSION))
    {
        layout->addWidget(label(
            u"Jump to live chat, then use Back to reading spot in the split menu to return to your message."_s,
            dialog));
        layout->addWidget(label(
            u"Test Drive keeps the choices you save. The channel picker explains what’s missing, and empty searches show a message."_s,
            dialog));
    }
    else if (Version::instance().version() == u"1.0.36"_s)
    {
        layout->addWidget(label(
            u"Jump to Live clears as soon as you reach the latest message after restoring a chat window."_s,
            dialog));
    }
    else if (Version::instance().version() == u"1.0.42"_s)
    {
        layout->addWidget(label(
            u"Common actions are at the top of the split menu. Find polls, predictions, and Vanity in More beside the message box. Search in Settings opens matching advanced options."_s,
            dialog));
    }
    else if (Version::instance().version() == u"1.0.40"_s)
    {
        layout->addWidget(label(
            u"Scroll up past the oldest chat message to read your saved logs. Older pages keep your place and mark gaps. Scroll down past the last saved message to return to chat."_s,
            dialog));
    }
    else if (Version::instance().version() == u"1.0.37"_s ||
             Version::instance().version() == u"1.0.38"_s)
    {
        layout->addWidget(label(
            Version::instance().version() == u"1.0.38"_s
                ? u"Preview chat tabs from saved windows and choose which ones to open. On Mac, the update window shows how to replace the app and check the version."_s
                : u"Getting started helps you open your first chat and preview tabs from another fork. Imported tabs open in a separate window."_s,
            dialog));
        auto *started = new QPushButton(u"Getting started…"_s, dialog);
        layout->addWidget(started, 0, Qt::AlignLeft);
        QObject::connect(started, &QPushButton::clicked, dialog, [dialog, window] {
            dialog->accept();
            showMuggyRinoWelcome(window);
        });
    }
    if (hasWorkspaceBeforeUpdate())
    {
        layout->addWidget(label(u"Your main workspace from before the update can open in a separate window."_s, dialog));
        auto *workspace = new QPushButton(u"Open pre-update workspace"_s, dialog);
        layout->addWidget(workspace, 0, Qt::AlignLeft);
        QObject::connect(workspace, &QPushButton::clicked, dialog, [dialog, window] {
            dialog->accept();
            openWorkspaceBeforeUpdate(window);
        });
    }
    auto *notes = new QPushButton(u"Public release notes"_s, dialog);
    layout->addWidget(notes, 0, Qt::AlignLeft);
    QObject::connect(notes, &QPushButton::clicked, dialog, [] {
        QDesktopServices::openUrl(QUrl(QStringView(RELEASES).toString()));
    });
    addClose(dialog, layout);
    dialog->resize(470, dialog->sizeHint().height());
    dialog->show();
}

void maybeShowMuggyRinoWhatsNew(Window *window, bool newProfile)
{
    auto *settings = getSettings();
    if (!settings->isSaveEnabled())
    {
        return;
    }
    const auto currentString = Version::instance().version();
    const auto previousString = seenVersion().getValue();
    const auto current = QVersionNumber::fromString(currentString);
    const auto previous = QVersionNumber::fromString(previousString);
    if (current.isNull() || (!previous.isNull() && current <= previous))
    {
        return;
    }

    seenVersion() = currentString;
    settings->requestSave();
    if (!newProfile)
    {
        showMuggyRinoWhatsNew(window);
    }
}

}  // namespace chatterino
