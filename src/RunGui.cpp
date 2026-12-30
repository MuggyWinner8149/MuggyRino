// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "RunGui.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/Window.hpp"
#include "widgets/dialogs/MuggyRinoSetupSupport.hpp"
#include "widgets/dialogs/TestDriveDialog.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "common/Modes.hpp"
#include "common/network/NetworkManager.hpp"
#include "common/QLogging.hpp"
#include "common/Version.hpp"
#include "singletons/CrashHandler.hpp"
#include "singletons/MuggyRinoUpdater.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Resources.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Updates.hpp"
#include "singletons/WindowManager.hpp"
#include "util/StorageReview.hpp"
#include "util/CombinePath.hpp"
#include "util/SelfCheck.hpp"
#include "util/UnixSignalHandler.hpp"
#include "widgets/dialogs/LastRunCrashDialog.hpp"
#include "widgets/Scrollbar.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/splits/SplitInput.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPalette>
#include <QPointer>
#include <QSaveFile>
#include <QSessionManager>
#include <QStyle>
#include <QStyleFactory>
#include <QTimer>
#include <QTextEdit>
#include <QWheelEvent>
#include <Qt>
#include <QtConcurrent>

#include <csignal>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <tuple>

#ifdef USEWINSDK
#    include "util/WindowsHelper.hpp"
#endif

#ifdef C_USE_BREAKPAD
#    include <QBreakpadHandler.h>
#endif

#ifdef Q_OS_MAC
#    include "corefoundation/CFBundle.h"
#endif

extern void qt_set_sequence_auto_mnemonic(bool b);

namespace chatterino {
namespace {

// Drive the real widgets in an isolated replay profile. Report the time from
// queuing the event to the first paint that sees its effect.
class ReplayInputProbe final : public QObject
{
public:
    ReplayInputProbe(WindowManager &windows, QString readyPath, QObject *parent)
        : QObject(parent)
        , windows_(windows)
        , readyPath_(std::move(readyPath))
    {
        auto *timer = new QTimer(this);
        QObject::connect(timer, &QTimer::timeout, this, [this] { this->sample(); });
        timer->start(1000);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == this->target_ && event->type() == QEvent::Paint &&
            this->applied_ && this->applied_())
        {
            this->finish();
        }
        return false;
    }

private:
    void finish()
    {
        const auto delay = this->elapsed_.nsecsElapsed() / 1e6;
        this->target_->removeEventFilter(this);
        this->target_.clear();
        this->applied_ = {};
        qInfo().noquote() << QStringLiteral("MUGGY_REPLAY_UI %1 %2")
                                 .arg(this->action_)
                                 .arg(delay, 0, 'f', 3);
        // The upcoming paint must see the simulated edit or scroll.
        QTimer::singleShot(0, this, std::move(this->restore_));
    }

    void sample()
    {
        if (!this->ready_)
        {
            this->ready_ = QFile::exists(this->readyPath_);
            if (!this->ready_)
            {
                return;
            }
        }
        if (this->applied_)
        {
            if (this->target_ && this->elapsed_.elapsed() < 3000)
            {
                return;
            }
            if (this->target_)
            {
                this->target_->removeEventFilter(this);
                this->target_.clear();
            }
            this->applied_ = {};
            this->restore_();
            this->restore_ = {};
            qInfo().noquote() << QStringLiteral("MUGGY_REPLAY_UI_TIMEOUT %1")
                                     .arg(this->action_);
        }

        auto &notebook = this->windows_.getMainWindow().getNotebook();
        auto *page = notebook.getSelectedPage();
        if (!page)
        {
            return;
        }
        auto *split = page->getSelectedSplit();
        // A restored layout may have a visible split before a widget receives
        // keyboard focus, particularly on hosted desktops.
        if (!split && !page->getSplits().empty())
        {
            split = page->getSplits().front();
        }
        if (!split || !split->isVisible())
        {
            return;
        }
        this->typing_ = !this->typing_;
        if (this->typing_)
        {
            auto *editor = split->getInput().findChild<QTextEdit *>();
            if (!editor || !editor->isVisible() || !editor->toPlainText().isEmpty())
            {
                return;
            }
            const bool readOnly = editor->isReadOnly();
            const QPointer<QTextEdit> guarded(editor);
            editor->setReadOnly(false);
            this->start(editor->viewport(), QStringLiteral("typing"), [guarded] {
                return guarded && guarded->toPlainText() == QStringLiteral("x");
            }, [guarded, readOnly] {
                if (guarded)
                {
                    guarded->clear();
                    guarded->setReadOnly(readOnly);
                }
            });
            QCoreApplication::postEvent(
                editor, new QKeyEvent(QEvent::KeyPress, Qt::Key_X,
                                      Qt::NoModifier, QStringLiteral("x")));
            return;
        }

        auto &view = split->getChannelView();
        auto &scroll = view.getScrollBar();
        if (!view.isVisible() || !scroll.isAtBottom() ||
            scroll.getBottom() <= scroll.getMinimum())
        {
            return;
        }
        const QPointer<ChannelView> guarded(&view);
        this->start(&view, QStringLiteral("scrolling"), [guarded] {
            if (!guarded)
            {
                return false;
            }
            // The scrollbar coordinate system advances as new messages
            // arrive. Look for movement away from its current live edge.
            const auto &bar = guarded->getScrollBar();
            return !bar.isAtBottom() &&
                   bar.getDesiredValue() < bar.getBottom() &&
                   bar.getCurrentValue() < bar.getBottom();
        }, [guarded] {
            if (guarded)
            {
                guarded->getScrollBar().scrollToBottom(false);
            }
        });
        const QPoint point(16, 16);
        QCoreApplication::postEvent(
            &view, new QWheelEvent(point, view.mapToGlobal(point), {}, QPoint(0, 120),
                                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                                   false));
    }

    void start(QWidget *target, QString action, std::function<bool()> applied,
               std::function<void()> restore)
    {
        this->target_ = target;
        this->action_ = std::move(action);
        this->applied_ = std::move(applied);
        this->restore_ = std::move(restore);
        this->target_->installEventFilter(this);
        this->elapsed_.start();
    }

    WindowManager &windows_;
    QString readyPath_;
    QPointer<QWidget> target_;
    QElapsedTimer elapsed_;
    QString action_;
    std::function<bool()> applied_;
    std::function<void()> restore_;
    bool ready_ = false;
    bool typing_ = false;
};

QString guiActivationServerName(const Paths &paths)
{
    auto identity = paths.rootAppDataDirectory.toUtf8();
#ifdef Q_OS_WIN

    identity += '\n';
    identity +=
        QString::fromStdWString(Version::instance().appUserModelID()).toUtf8();
#else

    identity += '\n';
    identity += Version::instance().updateChannel().toUtf8();
#endif
    const auto hash =
        QCryptographicHash::hash(identity, QCryptographicHash::Sha256);
    return QStringLiteral("muggyrino-gui-activate-%1")
        .arg(QString::fromLatin1(hash.toHex().left(24)));
}

void writeMigrationReadyMarker(const Args &args)
{
    if (!args.migrationReadyFile.has_value())
    {
        return;
    }

    const auto markerPath =
        validatedMigrationReadyFilePath(*args.migrationReadyFile);
    if (!markerPath.has_value())
    {
        qCWarning(chatterinoApp)
            << "Refusing an invalid migration readiness marker path"
            << *args.migrationReadyFile;
        return;
    }

    QSaveFile marker(*markerPath);
    if (!marker.open(QIODevice::WriteOnly) || marker.write("ready\n") != 6 ||
        !marker.commit())
    {
        qCWarning(chatterinoApp)
            << "Could not write migration readiness marker" << *markerPath;
    }
}

void restoreGuiInstance()
{
    if (isAppAboutToQuit())
    {
        return;
    }

    auto *app = dynamic_cast<Application *>(tryGetApp());
    if (app == nullptr || app->getWindows() == nullptr)
    {
        return;
    }

    app->getWindows()->showMainWindow();
}

std::unique_ptr<QLocalServer> createGuiActivationServer(const Paths &paths)
{
    auto server = std::make_unique<QLocalServer>();
    const auto serverName = guiActivationServerName(paths);

    if (!server->listen(serverName))
    {
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (!socket.waitForConnected(100))
        {
            QLocalServer::removeServer(serverName);
            if (!server->listen(serverName))
            {
                qCWarning(chatterinoApp)
                    << "Failed to listen for MuggyRino activation requests:"
                    << server->errorString();
                return nullptr;
            }
        }
        else
        {
            qCDebug(chatterinoApp)
                << "MuggyRino activation server already exists.";
            return nullptr;
        }
    }

    QObject::connect(server.get(), &QLocalServer::newConnection, qApp,
                     [server = server.get()] {
                         while (auto *socket = server->nextPendingConnection())
                         {
                             socket->deleteLater();
                         }
                         restoreGuiInstance();
                     });
    QObject::connect(qApp, &QApplication::aboutToQuit, server.get(),
                     &QLocalServer::close);

    return server;
}

void installCustomPalette()
{

    auto dark = QApplication::palette();

    dark.setColor(QPalette::Window, QColor(22, 22, 22));
    dark.setColor(QPalette::WindowText, Qt::white);
    dark.setColor(QPalette::Text, Qt::white);
    dark.setColor(QPalette::Base, QColor("#333"));
    dark.setColor(QPalette::AlternateBase, QColor("#444"));
    dark.setColor(QPalette::ToolTipBase, Qt::white);
    dark.setColor(QPalette::ToolTipText, Qt::black);
    dark.setColor(QPalette::Dark, QColor(35, 35, 35));
    dark.setColor(QPalette::Shadow, QColor(20, 20, 20));
    dark.setColor(QPalette::Button, QColor(70, 70, 70));
    dark.setColor(QPalette::ButtonText, Qt::white);
    dark.setColor(QPalette::BrightText, Qt::red);
    dark.setColor(QPalette::Link, QColor(42, 130, 218));
    dark.setColor(QPalette::Highlight, QColor(42, 130, 218));
    dark.setColor(QPalette::HighlightedText, Qt::white);
    dark.setColor(QPalette::PlaceholderText, QColor(127, 127, 127));

    dark.setColor(QPalette::Disabled, QPalette::Highlight, QColor(80, 80, 80));
    dark.setColor(QPalette::Disabled, QPalette::HighlightedText,
                  QColor(127, 127, 127));
    dark.setColor(QPalette::Disabled, QPalette::ButtonText,
                  QColor(127, 127, 127));
    dark.setColor(QPalette::Disabled, QPalette::Text, QColor(127, 127, 127));
    dark.setColor(QPalette::Disabled, QPalette::WindowText,
                  QColor(127, 127, 127));

    QApplication::setPalette(dark);
}

void initQt(const Args &args, [[maybe_unused]] const Settings &settings)
{

    if (args.useOldScaling)
    {
        qCWarning(chatterinoApp) << "Using old scaling";
        QApplication::setAttribute(Qt::AA_Use96Dpi, true);
    }

#ifdef Q_OS_WIN32

    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
#endif

#ifdef Q_OS_LINUX
    const bool useQtSystemStyle = settings.useQtSystemStyle.getValue();
#else
    constexpr bool useQtSystemStyle = false;
#endif

    if (useQtSystemStyle)
    {
        qCInfo(chatterinoApp)
            << "Using the Linux desktop Qt style for application controls:"
            << (QApplication::style() != nullptr
                    ? QApplication::style()->objectName()
                    : QStringLiteral("unknown"));
    }
    else
    {
        QApplication::setStyle(QStyleFactory::create("Fusion"));
        installCustomPalette();
    }

#ifndef Q_OS_MAC
    QApplication::setWindowIcon(QIcon(":/icon.ico"));
#endif

#ifdef Q_OS_MAC

    QApplication::setAttribute(Qt::AA_DontShowShortcutsInContextMenus, false);

    qt_set_sequence_auto_mnemonic(true);
#endif

}

void showLastCrashDialog(const Args &args, const Paths &paths)
{
    auto *dialog = new LastRunCrashDialog(args, paths);

    dialog->exec();
}

#if defined(NDEBUG) && !defined(CHATTERINO_WITH_CRASHPAD)
std::chrono::steady_clock::time_point signalsInitTime;

[[noreturn]] void handleSignal(int signum)
{
    using namespace std::chrono_literals;

    if (std::chrono::steady_clock::now() - signalsInitTime > 30s &&
        getApp()->getCrashHandler()->shouldRecover())
    {
        QProcess proc;

#    ifdef Q_OS_MAC

        CFURLRef appUrlRef = CFBundleCopyBundleURL(CFBundleGetMainBundle());
        CFStringRef macPath =
            CFURLCopyFileSystemPath(appUrlRef, kCFURLPOSIXPathStyle);
        const char *pathPtr =
            CFStringGetCStringPtr(macPath, CFStringGetSystemEncoding());

        proc.setProgram("open");
        proc.setArguments({pathPtr, "-n", "--args", "--crash-recovery"});

        CFRelease(appUrlRef);
        CFRelease(macPath);
#    else
        proc.setProgram(QApplication::applicationFilePath());
        proc.setArguments({"--crash-recovery"});
#    endif

        proc.startDetached();
    }

    std::_Exit(signum);
}
#endif

void initSignalHandler()
{
#if defined(NDEBUG) && !defined(CHATTERINO_WITH_CRASHPAD)
    signalsInitTime = std::chrono::steady_clock::now();

    signal(SIGSEGV, handleSignal);
#endif

#if defined(Q_OS_UNIX)
    auto *sigintHandler = new UnixSignalHandler(SIGINT);
    QObject::connect(sigintHandler, &UnixSignalHandler::signalFired, [] {
        qCInfo(chatterinoApp) << "Received SIGINT, request application quit";
        requestApplicationQuit();
    });
    auto *sigtermHandler = new UnixSignalHandler(SIGTERM);
    QObject::connect(sigtermHandler, &UnixSignalHandler::signalFired, [] {
        qCInfo(chatterinoApp) << "Received SIGTERM, request application quit";
        requestApplicationQuit();
    });
#endif
}

#ifndef QT_NO_SESSIONMANAGER
void saveSessionState(Settings &settings)
{
    auto *app = dynamic_cast<Application *>(tryGetApp());
    if (app == nullptr || app->getWindows() == nullptr)
    {
        return;
    }

    app->getWindows()->save();
    settings.requestSave();
}
#endif

void clearCache(const QDir &dir, bool knownFilesOnly = false)
{
    size_t deletedCount = 0;
    if (QFileInfo(dir.absolutePath()).isSymLink())
    {
        return;
    }
    for (const auto &info : dir.entryInfoList(QDir::Files | QDir::NoSymLinks))
    {
        if (knownFilesOnly && !storage::isManagedCacheFile(info.fileName()))
        {
            continue;
        }
        if (info.lastModified().addDays(14) < QDateTime::currentDateTime())
        {
            bool res = QFile(info.absoluteFilePath()).remove();
            if (res)
            {
                ++deletedCount;
            }
        }
    }
    qCDebug(chatterinoCache)
        << "Deleted" << deletedCount << "files in" << dir.path();
}

void clearCrashes(QDir dir)
{

    if (!dir.cd("reports"))
    {

        return;
    }

    dir.setNameFilters({"*.dmp"});

    size_t deletedCount = 0;

    size_t filesToSkip = 5;
    for (auto &&info : dir.entryInfoList(QDir::Files, QDir::Time))
    {
        if (filesToSkip > 0)
        {
            filesToSkip--;
            continue;
        }

        if (QFile(info.absoluteFilePath()).remove())
        {
            deletedCount++;
        }
    }
    qCDebug(chatterinoApp) << "Deleted" << deletedCount << "crashdumps";
}
}

bool activateExistingGuiInstance(const Paths &paths)
{
    QLocalSocket socket;
    socket.connectToServer(guiActivationServerName(paths));
    if (!socket.waitForConnected(150))
    {
        return false;
    }

    socket.write("activate\n");
    socket.flush();
    socket.waitForBytesWritten(150);
    socket.disconnectFromServer();
    return true;
}

void runGui(QApplication &a, const Modes &modes, const Paths &paths,
            Settings &settings, const Args &args, Updates &updates,
            bool newProfile)
{
    initQt(args, settings);
    initResources();
    initSignalHandler();

#ifdef Q_OS_MACOS

    if (!args.isFramelessEmbed && !args.dontLoadMainWindow)
    {
        a.setQuitOnLastWindowClosed(false);
    }
#endif

#ifdef Q_OS_WIN
    if (args.crashRecovery)
    {
        showLastCrashDialog(args, paths);
    }
#endif

    selfcheck::checkWebp();

    QTimer::singleShot(60 * 1000, [cachePath = paths.cacheDirectory(),
                                   crashDirectory = paths.crashdumpDirectory,
                                   avatarPath = paths.twitchProfileAvatars] {
        std::ignore = QtConcurrent::run([cachePath] {
            clearCache(cachePath, true);
        });
        std::ignore = QtConcurrent::run([avatarPath] {
            clearCache(avatarPath);
        });
        std::ignore = QtConcurrent::run([crashDirectory] {
            clearCrashes(crashDirectory);
        });
    });

    chatterino::NetworkManager::init();

    QObject::connect(qApp, &QApplication::aboutToQuit, [] {
        MuggyRinoUpdater::instance().cancelPackage();
        auto *app = dynamic_cast<Application *>(tryGetApp());
        assert(app != nullptr);
        app->aboutToQuit();

        getSettings()->requestSave();
        getSettings()->disableSave();

        app->stop();
    });

    Application app(settings, paths, args, updates);
    app.initialize(settings, modes, paths);

    if (args.safeMode && modes.isPortable && !args.dontLoadMainWindow &&
        qEnvironmentVariableIntValue("MUGGYRINO_REPLAY_UI") == 1 &&
        qgetenv("CHATTERINO2_TWITCH_SERVER_HOST") == "127.0.0.1")
    {
        qInfo("MUGGY_REPLAY_UI_READY");
        new ReplayInputProbe(
            *app.getWindows(),
            QDir(paths.miscDirectory).filePath(QStringLiteral("replay-ui-ready")), &a);
    }

    pajlada::Signals::SignalHolder updateConnections;
    if (!args.safeMode && !args.isFramelessEmbed && !args.dontLoadMainWindow &&
        MuggyRinoUpdater::instance().isConfigured())
    {
        const auto checkForUpdates = [&settings] {
            if (settings.muggyAutomaticUpdateChecks.getValue())
            {
                MuggyRinoUpdater::instance().check();
            }
        };
        auto *updateTimer = new QTimer(&a);
        updateTimer->setTimerType(Qt::VeryCoarseTimer);
        QObject::connect(updateTimer, &QTimer::timeout, &a, checkForUpdates);
        updateTimer->start(std::chrono::hours(4));
        QTimer::singleShot(std::chrono::seconds(5), &a, checkForUpdates);
        settings.muggyAutomaticUpdateChecks.connect(checkForUpdates,
                                                   updateConnections, false);
        QObject::connect(&a, &QCoreApplication::aboutToQuit, updateTimer,
                         &QTimer::stop);
    }

#ifdef Q_OS_MACOS
    QObject macReopenContext;
    if (!args.isFramelessEmbed && !args.dontLoadMainWindow)
    {
        QObject::connect(
            &a, &QGuiApplication::applicationStateChanged, &macReopenContext,
            [&app](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive || isAppAboutToQuit())
                {
                    return;
                }

                for (auto *widget : QApplication::topLevelWidgets())
                {
                    if (widget != nullptr && widget->isVisible())
                    {
                        return;
                    }
                }

                app.getWindows()->showMainWindow();
            });
    }
#endif

#ifndef QT_NO_SESSIONMANAGER
    QObject::connect(qApp, &QGuiApplication::commitDataRequest, qApp,
                     [&settings](QSessionManager &) {
                         saveSessionState(settings);
                     });
    QObject::connect(qApp, &QGuiApplication::saveStateRequest, qApp,
                     [&settings](QSessionManager &) {
                         saveSessionState(settings);
                     });
#endif

    std::unique_ptr<QLocalServer> activationServer;
    if (!args.isFramelessEmbed)
    {
        activationServer = createGuiActivationServer(paths);
    }

    QTimer::singleShot(0, qApp, [&args] {
        writeMigrationReadyMarker(args);
    });
    if (!args.safeMode && !args.isFramelessEmbed && !args.dontLoadMainWindow &&
        !args.dontSaveSettings)
    {
        auto *windows = app.getWindows();
        QTimer::singleShot(0, windows, [windows, newProfile, &args] {
            auto &window = windows->getMainWindow();
            if (newProfile && !args.remoteRestart)
            {
                showMuggyRinoWelcome(&window);
            }
            maybeShowMuggyRinoWhatsNew(&window, newProfile);
        });
    }
    app.run();

    chatterino::NetworkManager::deinit();

#ifdef USEWINSDK

    flushClipboard();
#endif
}

}
