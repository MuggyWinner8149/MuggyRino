// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#ifdef CHATTERINO_HAVE_PLUGINS

#    include "common/websockets/WebSocketPool.hpp"
#    include "controllers/commands/CommandContext.hpp"
#    include "controllers/plugins/Plugin.hpp"
#    include "util/FunctionRef.hpp"

#    include <boost/signals2/signal.hpp>
#    include <pajlada/signals/signal.hpp>
#    include <pajlada/signals/signalholder.hpp>
#    include <QDir>
#    include <QFileInfo>
#    include <QFileSystemWatcher>
#    include <QHash>
#    include <QJsonArray>
#    include <QJsonObject>
#    include <QObject>
#    include <QString>
#    include <QSet>
#    include <QTimer>
#    include <sol/forward.hpp>

#    include <map>
#    include <memory>
#    include <utility>

struct lua_State;

namespace chatterino {

class Settings;
class Paths;

class PluginController : public QObject
{
    const Paths &paths;

public:
    explicit PluginController(const Paths &paths_);

    void initialize(Settings &settings);

    QString tryExecPluginCommand(const QString &commandName,
                                 const CommandContext &ctx);

    Plugin *getPluginByStatePtr(lua_State *L);

    /// Run `cb` on every loaded plugin, including those with load errors
    void forEachPlugin(
        FunctionRef<void(const std::unique_ptr<Plugin> &)>) const;

    const std::map<QString, AnyPlugin> &allPlugins() const;

    bool reload(const QString &id);
    bool isPausedForReview(const QString &id) const;
    bool needsReview(const QString &id) const;
    bool isRunningApprovedCopy(const QString &id) const;
    bool hasApprovedCopy(const QString &id) const;
    bool restoreApprovedCopy(const QString &id);
    int pendingReviewCount() const;
    QJsonObject approvedFiles(const QString &id) const;
    QJsonObject filesForReview(const QString &id) const;
    bool approveChanges(const QString &id, const QJsonObject &reviewedFiles);

    static bool isPluginEnabled(const QString &id);

    std::pair<bool, QStringList> updateCustomCompletions(
        const QString &query, const QString &fullTextContent,
        int cursorPosition, bool isFirstWord) const;

    WebSocketPool &webSocketPool();

    boost::signals2::signal<void(Plugin *)> onPluginLoaded;
    pajlada::Signals::NoArgSignal onPluginsUpdated;

private:
    void loadPlugins();
    void load(const QFileInfo &index, const QDir &pluginDir,
              const PluginMeta &meta, const QJsonObject &approved);

    void openLibrariesFor(Plugin *plugin);

    void initSol(sol::state_view &lua, Plugin *plugin);

    static void loadChatterinoLib(lua_State *l);
    bool tryLoadFromDir(const QDir &pluginDir);
    bool loadApprovedCopy(const QString &id, const QDir &installedDirectory);
    void rememberApproval(const QString &id, const QJsonObject &files);
    bool watchFiles(const QString &id, const QStringList &paths);
    void checkChangedPlugins();
    void pauseForReview(const QString &id, const QDir &directory);
    void unregisterPluginCommands(const AnyPlugin &plugin);

    void queueChangeNotification();

    std::map<QString, AnyPlugin> plugins_;
    QFileSystemWatcher filesWatcher_;
    QTimer fileChangeTimer_;
    QHash<QString, QString> watchedPluginByPath_;
    QHash<QString, QStringList> watchedPaths_;
    QSet<QString> pendingFileChanges_;
    QSet<QString> pausedPlugins_;
    pajlada::Signals::SignalHolder approvalConnections_;
    WebSocketPool webSocketPool_;

    std::vector<
        std::pair<std::string, std::function<sol::object(sol::state_view)>>>
        loaders_;

    bool changeNotificationQueued = false;

    friend class PluginControllerAccess;
};

}
#endif
