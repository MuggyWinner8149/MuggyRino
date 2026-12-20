// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#ifdef CHATTERINO_HAVE_PLUGINS
#    include "controllers/plugins/PluginController.hpp"

#    include "Application.hpp"
#    include "common/Args.hpp"
#    include "common/network/NetworkCommon.hpp"
#    include "common/QLogging.hpp"
#    include "controllers/commands/CommandContext.hpp"
#    include "controllers/commands/CommandController.hpp"
#    include "controllers/plugins/api/Accounts.hpp"
#    include "controllers/plugins/api/ChannelRef.hpp"
#    include "controllers/plugins/api/ConnectionHandle.hpp"
#    include "controllers/plugins/api/DateTime.hpp"
#    include "controllers/plugins/api/DebugLibrary.hpp"
#    include "controllers/plugins/api/HTTPRequest.hpp"
#    include "controllers/plugins/api/HTTPResponse.hpp"
#    include "controllers/plugins/api/Images.hpp"
#    include "controllers/plugins/api/IOWrapper.hpp"
#    include "controllers/plugins/api/JSON.hpp"
#    include "controllers/plugins/api/Menu.hpp"
#    include "controllers/plugins/api/Message.hpp"
#    include "controllers/plugins/api/WebSocket.hpp"
#    include "controllers/plugins/api/WindowManager.hpp"
#    include "controllers/plugins/LuaAPI.hpp"
#    include "controllers/plugins/LuaUtilities.hpp"
#    include "controllers/plugins/SolTypes.hpp"
#    include "messages/MessageBuilder.hpp"
#    include "messages/MessageElement.hpp"
#    include "singletons/Paths.hpp"
#    include "singletons/Settings.hpp"
#    include "singletons/WindowManager.hpp"
#    include "util/Variant.hpp"
#    include "widgets/splits/SplitContainer.hpp"
#    include "widgets/Window.hpp"

#    include <lauxlib.h>
#    include <lua.h>
#    include <lualib.h>
#    include <QCryptographicHash>
#    include <QDirIterator>
#    include <QFile>
#    include <QJsonDocument>
#    include <QRegularExpression>
#    include <QTemporaryDir>
#    include <sol/overload.hpp>
#    include <sol/sol.hpp>
#    include <sol/types.hpp>
#    include <sol/variadic_args.hpp>
#    include <sol/variadic_results.hpp>

#    include <algorithm>
#    include <memory>
#    include <utility>
#    include <variant>

namespace chatterino {
namespace {

constexpr qint64 MAX_PLUGIN_BYTES = 128 * 1024 * 1024;
constexpr qint64 MAX_METADATA_BYTES = 2 * 1024 * 1024;

struct PluginFiles {
    QJsonObject revision;
    QStringList watchedPaths;
};

std::optional<PluginFiles> snapshotFiles(const QDir &pluginDir)
{
    constexpr qsizetype MAX_PATHS = 4096;
    const auto root = pluginDir.absolutePath();
    const QFileInfo rootInfo(root);
    if (!rootInfo.isDir() || rootInfo.isSymLink())
    {
        return std::nullopt;
    }

    PluginFiles snapshot;
    QStringList directories{root};
    qint64 bytesRemaining = MAX_PLUGIN_BYTES;
    for (qsizetype next = 0; next < directories.size(); ++next)
    {
        const auto directory = directories.at(next);
        snapshot.watchedPaths.append(directory);
        QDirIterator entries(directory,
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        while (entries.hasNext())
        {
            entries.next();
            const auto info = entries.fileInfo();
            const auto relative = pluginDir.relativeFilePath(info.absoluteFilePath());
            // A plug-in's writable data and repository internals are not code.
            if (relative == QStringLiteral("data") || relative == QStringLiteral(".git"))
            {
                continue;
            }
            if (info.isSymLink() ||
                directories.size() + snapshot.watchedPaths.size() >= MAX_PATHS)
            {
                return std::nullopt;
            }
            if (info.isDir())
            {
                directories.append(info.absoluteFilePath());
                continue;
            }
            QFile file(info.absoluteFilePath());
            if (!info.isFile() || !file.open(QIODevice::ReadOnly) ||
                file.size() > bytesRemaining)
            {
                return std::nullopt;
            }
            QCryptographicHash hash(QCryptographicHash::Sha256);
            while (!file.atEnd())
            {
                const auto chunk = file.read(64 * 1024);
                if (chunk.isEmpty() || chunk.size() > bytesRemaining)
                {
                    return std::nullopt;
                }
                bytesRemaining -= chunk.size();
                hash.addData(chunk);
            }
            if (file.error() != QFileDevice::NoError)
            {
                return std::nullopt;
            }
            snapshot.revision.insert(relative, QString::fromLatin1(hash.result().toHex()));
            snapshot.watchedPaths.append(info.absoluteFilePath());
        }
    }
    if (!snapshot.revision.contains(QStringLiteral("init.lua")) ||
        !snapshot.revision.contains(QStringLiteral("info.json")))
    {
        return std::nullopt;
    }
    return snapshot;
}

QDir pluginDirectory(const AnyPlugin &plugin)
{
    return std::visit(variant::Overloaded{
        [](const PluginPtr &entry) { return entry->installedDirectory(); },
        [](const UnloadedPlugin &entry) { return entry.loadDirectory; },
    }, plugin);
}

QString sha256Hex(QByteArrayView data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QDir approvedCopyDirectory(const Paths &paths, const QString &id,
                            const QJsonObject &revision)
{
    const auto key = sha256Hex(id.toUtf8());
    const auto digest = sha256Hex(QJsonDocument(revision).toJson(QJsonDocument::Compact));
    return QDir(QDir(paths.miscDirectory).absoluteFilePath(
        QStringLiteral("ApprovedPlugins/%1/%2").arg(key, digest)));
}

std::optional<PluginMeta> readPluginMetadata(const QDir &directory,
                                             const QJsonObject &revision)
{
    QFile file(directory.filePath(QStringLiteral("info.json")));
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_METADATA_BYTES)
    {
        return std::nullopt;
    }
    const auto content = file.read(MAX_METADATA_BYTES + 1);
    if (!file.atEnd() || file.error() != QFileDevice::NoError ||
        content.size() > MAX_METADATA_BYTES ||
        (!revision.isEmpty() &&
         revision.value(QStringLiteral("info.json")).toString() != sha256Hex(content)))
    {
        return std::nullopt;
    }
    const auto doc = QJsonDocument::fromJson(content);
    return doc.isObject() ? std::optional{PluginMeta(doc.object())} : std::nullopt;
}

bool saveApprovedCopy(const QDir &source, const QDir &destination,
                      const QJsonObject &revision)
{
    QDir root(QFileInfo(destination.absolutePath()).absolutePath());
    if (QFileInfo(root.absolutePath()).isSymLink() ||
        QFileInfo(QFileInfo(root.absolutePath()).absolutePath()).isSymLink())
    {
        return false;
    }
    if (const auto existing = snapshotFiles(destination);
        existing && existing->revision == revision)
    {
        return true;
    }

    if (!root.mkpath(QStringLiteral(".")))
    {
        return false;
    }
    QTemporaryDir staging(root.filePath(QStringLiteral("Pending-XXXXXX")));
    if (!staging.isValid())
    {
        return false;
    }

    const QDir copied(staging.path());
    qint64 remaining = MAX_PLUGIN_BYTES;
    for (auto it = revision.begin(); it != revision.end(); ++it)
    {
        const auto name = it.key();
        const QFileInfo info(source.absoluteFilePath(name));
        if (!info.isFile() || info.isSymLink() ||
            info.canonicalFilePath() != QDir(source.canonicalPath()).filePath(name))
        {
            return false;
        }
        const QDir destinationParent(QFileInfo(copied.filePath(name)).absolutePath());
        QFile input(info.absoluteFilePath());
        QFile output(copied.filePath(name));
        if (!destinationParent.mkpath(QStringLiteral(".")) ||
            !input.open(QIODevice::ReadOnly) || input.size() > remaining ||
            !output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        {
            return false;
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        while (!input.atEnd())
        {
            const auto chunk = input.read(64 * 1024);
            if (chunk.isEmpty() || chunk.size() > remaining ||
                output.write(chunk) != chunk.size())
            {
                return false;
            }
            remaining -= chunk.size();
            hash.addData(chunk);
        }
        if (!output.flush() || input.error() != QFileDevice::NoError ||
            hash.result().toHex() != it.value().toString().toLatin1())
        {
            return false;
        }
    }

    // Promote the checked copy as one directory, so a partial copy is never used.
    if (destination.exists())
    {
        const QFileInfo existing(destination.absolutePath());
        if (existing.isSymLink() || !QDir(destination).removeRecursively())
        {
            return false;
        }
    }
    if (!root.rename(QFileInfo(staging.path()).fileName(), destination.dirName()))
    {
        return false;
    }
    staging.setAutoRemove(false);
    return true;
}

void pruneApprovedCopies(const QDir &current, const QDir &previous)
{
    const QDir root(QFileInfo(current.absolutePath()).absolutePath());
    static const QRegularExpression snapshotName(QStringLiteral("^[a-f0-9]{64}$"));
    for (const auto &dir : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
    {
        if (dir.fileName() != current.dirName() && dir.fileName() != previous.dirName() &&
            snapshotName.match(dir.fileName()).hasMatch())
        {
            QDir(dir.absoluteFilePath()).removeRecursively();
        }
    }
}

}  // namespace

PluginController::PluginController(const Paths &paths_)
    : paths(paths_)
{
    this->loaders_.emplace_back("chatterino.json", &lua::api::loadJson);
    this->fileChangeTimer_.setSingleShot(true);
    this->fileChangeTimer_.setInterval(160);
    QObject::connect(&this->fileChangeTimer_, &QTimer::timeout, this,
                     [this] { this->checkChangedPlugins(); });
    const auto queueCheck = [this](const QString &path) {
        if (const auto id = this->watchedPluginByPath_.value(path); !id.isEmpty())
        {
            this->pendingFileChanges_.insert(id);
            if (!this->fileChangeTimer_.isActive())
            {
                this->fileChangeTimer_.start();
            }
        }
    };
    QObject::connect(&this->filesWatcher_, &QFileSystemWatcher::fileChanged,
                     this, queueCheck);
    QObject::connect(&this->filesWatcher_, &QFileSystemWatcher::directoryChanged,
                     this, queueCheck);
}

void PluginController::initialize(Settings &settings)
{

    settings.approvedPluginFiles.connect([this] {
        for (auto it = this->watchedPaths_.cbegin(); it != this->watchedPaths_.cend(); ++it)
        {
            this->pendingFileChanges_.insert(it.key());
        }
        if (!this->pendingFileChanges_.isEmpty())
        {
            this->fileChangeTimer_.start();
        }
    }, this->approvalConnections_, false);
    settings.pluginsEnabled.connect([this](bool enabled) {
        if (enabled)
        {
            this->loadPlugins();
        }
        else
        {

            for (const auto &[id, plugin] : this->plugins_)
            {
                this->unregisterPluginCommands(plugin);
                this->watchFiles(id, {});
            }
            this->plugins_.clear();
            this->queueChangeNotification();
        }
    });
}

void PluginController::loadPlugins()
{
    for (const auto &[id, plugin] : this->plugins_)
    {
        this->unregisterPluginCommands(plugin);
        this->watchFiles(id, {});
    }
    this->plugins_.clear();
    auto dir = QDir(this->paths.pluginsDirectory);
    qCDebug(chatterinoLua) << "Loading plugins in" << dir.path();
    for (const auto &info :
         dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        auto pluginDir = QDir(info.absoluteFilePath());
        this->tryLoadFromDir(pluginDir);
    }
    for (const auto &id : getSettings()->enabledPlugins.getValue())
    {
        if (!this->plugins_.contains(id) && !id.isEmpty() &&
            id != QStringLiteral(".") && id != QStringLiteral("..") &&
            QFileInfo(id).fileName() == id && !id.contains(u'\\') && !id.contains(u':') &&
            this->hasApprovedCopy(id))
        {
            this->tryLoadFromDir(QDir(dir.filePath(id)));
        }
    }
    this->queueChangeNotification();
}

bool PluginController::tryLoadFromDir(const QDir &pluginDir)
{
    const auto id = pluginDir.dirName();
    const bool willRun = PluginController::isPluginEnabled(id) &&
                         getSettings()->pluginsEnabled && !getApp()->getArgs().safeMode;
    std::optional<PluginFiles> files;
    auto approved = this->approvedFiles(id);
    if (willRun)
    {
        files = snapshotFiles(pluginDir);
        if (!files || this->pausedPlugins_.contains(id) ||
            (!approved.isEmpty() && files->revision != approved))
        {
            this->pauseForReview(id, pluginDir);
            return getSettings()->restoredPlugins.getValue().contains(id) &&
                   this->loadApprovedCopy(id, pluginDir);
        }
    }
    const QFileInfo index(pluginDir.filePath(QStringLiteral("init.lua")));
    const auto meta = readPluginMetadata(pluginDir, files ? files->revision : QJsonObject{});
    if (!index.isFile() || !meta)
    {
        qCWarning(chatterinoLua) << "Could not read plug-in files in" << pluginDir.path();
        if (willRun)
        {
            this->pauseForReview(id, pluginDir);
        }
        return false;
    }

    if (!meta->isValid())
    {
        qCWarning(chatterinoLua)
            << "Plugin from" << pluginDir << "is invalid because:";
        for (const auto &why : meta->errors)
        {
            qCWarning(chatterinoLua) << "- " << why;
        }

        this->plugins_.insert(
            {pluginDir.dirName(),
             UnloadedPlugin{pluginDir.dirName(), *meta, pluginDir}});
        this->queueChangeNotification();
        return false;
    }
    if (files)
    {
        if (!this->watchFiles(id, files->watchedPaths))
        {
            this->pauseForReview(id, pluginDir);
            return false;
        }
        if (approved.isEmpty())
        {
            approved = files->revision;
            this->rememberApproval(id, approved);
        }
        const auto backup = approvedCopyDirectory(this->paths, id, approved);
        if (!backup.exists() && !saveApprovedCopy(pluginDir, backup, approved))
        {
            qCWarning(chatterinoLua) << "Could not save the last approved copy for" << id;
        }
    }
    this->load(index, pluginDir, *meta, approved);
    return true;
}

void PluginController::openLibrariesFor(Plugin *plugin)
{
    auto *L = plugin->state_;
    lua::StackGuard guard(L);
    sol::state_view lua(L);

    static const std::vector<luaL_Reg> loadedlibs = {
        luaL_Reg{LUA_GNAME, luaopen_base},

        luaL_Reg{LUA_COLIBNAME, luaopen_coroutine},
        luaL_Reg{LUA_TABLIBNAME, luaopen_table},

        luaL_Reg{LUA_STRLIBNAME, luaopen_string},
        luaL_Reg{LUA_MATHLIBNAME, luaopen_math},
        luaL_Reg{LUA_UTF8LIBNAME, luaopen_utf8},
        luaL_Reg{LUA_LOADLIBNAME, luaopen_package},
    };

    for (const auto &reg : loadedlibs)
    {
        luaL_requiref(L, reg.name, reg.func, int(true));
        lua_pop(L, 1);
    }
    luaL_requiref(L, LUA_IOLIBNAME, luaopen_io, int(false));
    lua_setfield(L, LUA_REGISTRYINDEX, lua::api::REG_REAL_IO_NAME);

    auto r = lua.registry();
    auto g = lua.globals();
    auto c2 = lua.create_table();
    g["c2"] = c2;

#    ifndef NDEBUG
    lua.registry()["real_load"] = lua.globals()["load"];
#    endif

    g["loadfile"] = sol::nil;
    g["dofile"] = sol::nil;

    {
        auto package = g["package"];
        package["cpath"] = "";
        package["path"] = "";

        sol::protected_function tbremove = g["table"]["remove"];

        sol::table searchers = package["searchers"];
        for (int i = 0; i < 3; i++)
        {
            tbremove(searchers);
        }
        searchers.add(&lua::api::searcherRelative);
        searchers.add(&lua::api::searcherAbsolute);
    }

    {
        auto c2io = lua.create_table();
        auto realio = r[lua::api::REG_REAL_IO_NAME];
        c2io["type"] = realio["type"];
        g["io"] = c2io;

        r[LUA_LOADED_TABLE]["io"] = c2io;

        r["_IO_input"] = sol::nil;
        r["_IO_output"] = sol::nil;
    }

    {
        auto debuglib = lua.create_table();
        g["debug"] = debuglib;

        debuglib.set_function("traceback", lua::api::debugTraceback);
    }
    PluginController::initSol(lua, plugin);
}

void PluginController::initSol(sol::state_view &lua, Plugin *plugin)
{
    auto g = lua.globals();

    g.set_function("print", &lua::api::g_print);
    g.set_function("load", &lua::api::g_load);

    sol::table c2 = g["c2"];
    c2.set_function("register_command",
                    [plugin](const QString &name, sol::protected_function cb) {
                        return plugin->registerCommand(name, std::move(cb));
                    });
    c2.set_function("register_callback", &lua::api::c2_register_callback);
    c2.set_function("log", &lua::api::c2_log);
    c2.set_function("later", &lua::api::c2_later);

    lua::api::ChannelRef::createUserType(c2);
    lua::api::HTTPResponse::createUserType(c2);
    lua::api::HTTPRequest::createUserType(c2);
    lua::api::WebSocket::createUserType(c2, plugin);
    lua::api::ConnectionHandle::createUserType(c2);
    lua::api::message::createUserType(c2);
    lua::api::createAccounts(c2);
    lua::api::images::createUserTypes(c2);
    lua::api::windowmanager::createUserTypes(c2);
    lua::api::datetime::createUserTypes(c2);
    lua::api::menu::createUserType(c2);
    c2["SplitContainerNodeType"] =
        lua::createEnumTable<SplitContainer::Node::Type>(lua);
    c2["WindowType"] = lua::createEnumTable<WindowType>(lua);
    c2["windows"] = getApp()->getWindows();
    c2["ChannelType"] = lua::createEnumTable<Channel::Type>(lua);
    c2["HTTPMethod"] = lua::createEnumTable<NetworkRequestType>(lua);
    c2["EventType"] = lua::createEnumTable<lua::api::EventType>(lua);
    c2["LogLevel"] = lua::createEnumTable<lua::api::LogLevel>(lua);
    c2["MessageFlag"] =
        lua::createEnumTable<MessageFlag, MessageFlag::None>(lua);
    c2["MessageElementFlag"] = lua::createEnumTable<MessageElementFlag>(lua);
    c2["FontStyle"] = lua::createEnumTable<FontStyle>(lua);
    c2["MessageContext"] = lua::createEnumTable<MessageContext>(lua);
    c2["LinkType"] =
        lua::createEnumTable<lua::api::message::ExposedLinkType>(lua);

    sol::table io = g["io"];
    io.set_function(
        "open", sol::overload(&lua::api::io_open, &lua::api::io_open_modeless));
    io.set_function("lines", sol::overload(&lua::api::io_lines,
                                           &lua::api::io_lines_noargs));
    io.set_function("input", sol::overload(&lua::api::io_input_argless,
                                           &lua::api::io_input_name,
                                           &lua::api::io_input_file));
    io.set_function("output", sol::overload(&lua::api::io_output_argless,
                                            &lua::api::io_output_name,
                                            &lua::api::io_output_file));
    io.set_function("close", sol::overload(&lua::api::io_close_argless,
                                           &lua::api::io_close_file));
    io.set_function("flush", sol::overload(&lua::api::io_flush_argless,
                                           &lua::api::io_flush_file));
    io.set_function("read", &lua::api::io_read);
    io.set_function("write", &lua::api::io_write);
    io.set_function("popen", &lua::api::io_popen);
    io.set_function("tmpfile", &lua::api::io_tmpfile);

    sol::table package = g["package"];
    package.set_function("loadlib", &lua::api::package_loadlib);

    for (const auto &[name, fn] : this->loaders_)
    {
        package["preload"][name] = [fn](sol::this_main_state state) {
            sol::state_view sv(state);
            return fn(sv);
        };
    }
}

void PluginController::load(const QFileInfo &index, const QDir &pluginDir,
                            const PluginMeta &meta, const QJsonObject &approved)
{
    auto pluginName = pluginDir.dirName();
    lua_State *l = luaL_newstate();
    auto plugin = std::make_unique<Plugin>(pluginName, l, meta, index.absoluteDir());
    plugin->installedDirectory_ = pluginDir;
    plugin->approvedFiles_ = approved;
    auto *temp = plugin.get();
    this->plugins_.insert({pluginName, std::move(plugin)});
    this->queueChangeNotification();

    if (getApp()->getArgs().safeMode)
    {

        qCWarning(chatterinoLua) << "Skipping loading plugin " << meta.name
                                 << " because safe mode is enabled.";
        return;
    }
    this->openLibrariesFor(temp);

    if (!PluginController::isPluginEnabled(pluginName) ||
        !getSettings()->pluginsEnabled)
    {
        qCDebug(chatterinoLua) << "Skipping loading" << pluginName << "("
                               << meta.name << ") because it is disabled";
        return;
    }
    temp->dataDirectory().mkpath(".");

    this->onPluginLoaded(temp);
    qCDebug(chatterinoLua) << "Running lua file:" << index;
    int err = temp->loadLuaFile(l, index.absoluteFilePath(), nullptr);
    if (err == LUA_OK)
    {
        err = lua_pcall(l, 0, LUA_MULTRET, 0);
    }
    if (err != 0)
    {
        temp->error_ = lua::humanErrorText(l, err);
        qCWarning(chatterinoLua)
            << "Failed to load" << pluginName << "plugin from" << index << ": "
            << temp->error_;
        return;
    }
    qCInfo(chatterinoLua) << "Loaded" << pluginName << "plugin from" << index;
}

QJsonObject PluginController::approvedFiles(const QString &id) const
{
    const auto approvals = getSettings()->approvedPluginFiles.getValue();
    const auto it = approvals.find(id.toStdString());
    if (it == approvals.end())
    {
        return {};
    }
    return QJsonDocument::fromJson(it->second.toUtf8()).object();
}

void PluginController::rememberApproval(const QString &id, const QJsonObject &files)
{
    auto approvals = getSettings()->approvedPluginFiles.getValue();
    approvals[id.toStdString()] = QString::fromUtf8(
        QJsonDocument(files).toJson(QJsonDocument::Compact));
    getSettings()->approvedPluginFiles = std::move(approvals);
    getSettings()->requestSave();
}

bool PluginController::watchFiles(const QString &id, const QStringList &paths)
{
    const auto previous = this->watchedPaths_.take(id);
    const auto activeFiles = this->filesWatcher_.files();
    const auto activeDirectories = this->filesWatcher_.directories();
    QStringList remove;
    QStringList add;
    for (const auto &path : previous)
    {
        if (!paths.contains(path))
        {
            this->watchedPluginByPath_.remove(path);
            if (activeFiles.contains(path) || activeDirectories.contains(path))
            {
                remove.append(path);
            }
        }
    }
    if (!remove.isEmpty())
    {
        this->filesWatcher_.removePaths(remove);
    }
    for (const auto &path : paths)
    {
        this->watchedPluginByPath_.insert(path, id);
        if (!activeFiles.contains(path) && !activeDirectories.contains(path))
        {
            add.append(path);
        }
    }
    if (!paths.isEmpty())
    {
        this->watchedPaths_.insert(id, paths);
    }
    return add.isEmpty() || this->filesWatcher_.addPaths(add).isEmpty();
}

void PluginController::checkChangedPlugins()
{
    const auto changed = std::exchange(this->pendingFileChanges_, QSet<QString>{});
    for (const auto &id : changed)
    {
        const auto it = this->plugins_.find(id);
        if (it == this->plugins_.end() || !std::holds_alternative<PluginPtr>(it->second) ||
            !this->watchedPaths_.contains(id))
        {
            continue;
        }
        const auto directory = pluginDirectory(it->second);
        const auto files = snapshotFiles(std::get<PluginPtr>(it->second)->loadDirectory());
        if (!files || files->revision != this->approvedFiles(id) ||
            !this->watchFiles(id, files->watchedPaths))
        {
            this->pauseForReview(id, directory);
        }
    }
}

void PluginController::unregisterPluginCommands(const AnyPlugin &plugin)
{
    if (const auto *loaded = std::get_if<PluginPtr>(&plugin))
    {
        for (const auto &[name, _] : (*loaded)->ownedCommands)
        {
            getApp()->getCommands()->unregisterPluginCommand(name);
        }
    }
}

void PluginController::pauseForReview(const QString &id, const QDir &directory)
{
    auto it = this->plugins_.find(id);
    PluginMeta meta;
    meta.name = id;
    if (it != this->plugins_.end())
    {
        meta = std::visit(variant::Overloaded{
            [](const PluginPtr &plugin) { return plugin->meta; },
            [](const UnloadedPlugin &plugin) { return plugin.meta; },
        }, it->second);
        this->unregisterPluginCommands(it->second);
    }
    this->plugins_.insert_or_assign(id, UnloadedPlugin{id, meta, directory});
    this->watchFiles(id, {});
    this->pausedPlugins_.insert(id);
    this->queueChangeNotification();
}

bool PluginController::isPausedForReview(const QString &id) const
{
    return this->needsReview(id) && !this->isRunningApprovedCopy(id);
}

bool PluginController::needsReview(const QString &id) const
{
    return this->pausedPlugins_.contains(id) && this->plugins_.contains(id) &&
           PluginController::isPluginEnabled(id);
}

bool PluginController::isRunningApprovedCopy(const QString &id) const
{
    const auto it = this->plugins_.find(id);
    if (it != this->plugins_.end())
    {
        if (const auto *loaded = std::get_if<PluginPtr>(&it->second))
        {
            return (*loaded)->loadDirectory().absolutePath() !=
                   (*loaded)->installedDirectory().absolutePath();
        }
    }
    return false;
}

int PluginController::pendingReviewCount() const
{
    return static_cast<int>(std::ranges::count_if(
        this->pausedPlugins_, [this](const auto &id) {
            return this->needsReview(id);
        }));
}

QJsonObject PluginController::filesForReview(const QString &id) const
{
    const auto it = this->plugins_.find(id);
    if (it != this->plugins_.end())
    {
        if (const auto files = snapshotFiles(pluginDirectory(it->second)))
        {
            return files->revision;
        }
    }
    return {};
}

bool PluginController::hasApprovedCopy(const QString &id) const
{
    const auto revision = this->approvedFiles(id);
    return !revision.isEmpty() && approvedCopyDirectory(this->paths, id, revision).exists();
}

bool PluginController::loadApprovedCopy(const QString &id, const QDir &installedDirectory)
{
    if (!PluginController::isPluginEnabled(id) || !getSettings()->pluginsEnabled ||
        getApp()->getArgs().safeMode)
    {
        return false;
    }
    const auto approved = this->approvedFiles(id);
    if (approved.isEmpty())
    {
        return false;
    }
    const auto backup = approvedCopyDirectory(this->paths, id, approved);
    const auto files = snapshotFiles(backup);
    if (!files || files->revision != approved)
    {
        return false;
    }
    const auto meta = readPluginMetadata(backup, approved);
    if (!meta || !meta->isValid() || !this->watchFiles(id, files->watchedPaths))
    {
        this->watchFiles(id, {});
        return false;
    }
    if (const auto it = this->plugins_.find(id); it != this->plugins_.end())
    {
        this->unregisterPluginCommands(it->second);
        this->plugins_.erase(it);
    }
    this->load(QFileInfo(backup.filePath(QStringLiteral("init.lua"))),
               installedDirectory, *meta, approved);
    const auto loaded = this->plugins_.find(id);
    if (loaded == this->plugins_.end() ||
        !std::holds_alternative<PluginPtr>(loaded->second) ||
        !std::get<PluginPtr>(loaded->second)->error().isNull())
    {
        this->pauseForReview(id, installedDirectory);
        return false;
    }
    return true;
}

bool PluginController::restoreApprovedCopy(const QString &id)
{
    if (!this->isPausedForReview(id) ||
        !this->loadApprovedCopy(id, pluginDirectory(this->plugins_.at(id))))
    {
        return false;
    }
    auto restored = getSettings()->restoredPlugins.getValue();
    if (!restored.contains(id))
    {
        restored.append(id);
        getSettings()->restoredPlugins = std::move(restored);
        getSettings()->requestSave();
    }
    return true;
}

bool PluginController::approveChanges(const QString &id, const QJsonObject &reviewedFiles)
{
    if (!this->needsReview(id) || reviewedFiles.isEmpty() ||
        reviewedFiles != this->filesForReview(id))
    {
        return false;
    }
    const auto directory = pluginDirectory(this->plugins_.at(id));
    const auto meta = readPluginMetadata(directory, reviewedFiles);
    const auto previous = approvedCopyDirectory(this->paths, id, this->approvedFiles(id));
    const auto backup = approvedCopyDirectory(this->paths, id, reviewedFiles);
    if (!meta || !meta->isValid() || !saveApprovedCopy(directory, backup, reviewedFiles))
    {
        return false;
    }
    auto restored = getSettings()->restoredPlugins.getValue();
    if (restored.removeAll(id) > 0)
    {
        getSettings()->restoredPlugins = std::move(restored);
    }
    this->rememberApproval(id, reviewedFiles);
    this->pausedPlugins_.remove(id);
    const bool loaded = this->reload(id) && !this->needsReview(id);
    if (loaded)
    {
        pruneApprovedCopies(backup, previous);
    }
    return loaded;
}

bool PluginController::reload(const QString &id)
{
    auto it = this->plugins_.find(id);
    if (it == this->plugins_.end())
    {
        return false;
    }

    const auto loadDir = pluginDirectory(it->second);
    this->unregisterPluginCommands(it->second);
    this->watchFiles(id, {});
    this->plugins_.erase(it);
    this->queueChangeNotification();
    this->tryLoadFromDir(loadDir);
    return true;
}

QString PluginController::tryExecPluginCommand(const QString &commandName,
                                               const CommandContext &ctx)
{
    for (const auto &[name, anyPlugin] : this->allPlugins())
    {
        const auto *oPl = std::get_if<PluginPtr>(&anyPlugin);
        if (oPl == nullptr)
        {
            continue;
        }
        const auto &plugin = *oPl;

        if (auto it = plugin->ownedCommands.find(commandName);
            it != plugin->ownedCommands.end())
        {
            sol::state_view lua(plugin->state_);
            sol::table args = lua.create_table_with(
                "words", ctx.words,                           //
                "channel", lua::api::ChannelRef(ctx.channel)  //
            );

            auto result =
                lua::tryCall<std::optional<QString>>(it->second, args);
            if (!result)
            {
                ctx.channel->addSystemMessage(
                    QStringView(
                        u"Failed to evaluate command from plugin %1: %2")
                        .arg(plugin->meta.name, result.error()));
                return {};
            }

            auto opt = result.value();
            if (!opt)
            {
                return {};
            }
            return *opt;
        }
    }
    qCCritical(chatterinoLua)
        << "Something's seriously up, no plugin owns command" << commandName
        << "yet a call to execute it came in";
    assert(false && "missing plugin command owner");
    return {};
}

bool PluginController::isPluginEnabled(const QString &id)
{
    auto vec = getSettings()->enabledPlugins.getValue();
    auto it = std::find(vec.begin(), vec.end(), id);
    return it != vec.end();
}

Plugin *PluginController::getPluginByStatePtr(lua_State *L)
{
    lua_geti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);

    auto *mainL = lua_tothread(L, -1);
    lua_pop(L, 1);
    L = mainL;
    for (const auto &[name, anyPlugin] : this->allPlugins())
    {
        const auto *oPl = std::get_if<PluginPtr>(&anyPlugin);
        if (oPl == nullptr)
        {
            continue;
        }
        const auto &plugin = *oPl;

        if (plugin->state_ == L)
        {
            return plugin.get();
        }
    }
    return nullptr;
}

void PluginController::forEachPlugin(
    FunctionRef<void(const std::unique_ptr<Plugin> &)> cb) const
{
    for (const auto &[_, anyPlugin] : this->allPlugins())
    {
        if (const auto *plugin = std::get_if<PluginPtr>(&anyPlugin))
        {
            cb(*plugin);
        }
    }
}

const std::map<QString, AnyPlugin> &PluginController::allPlugins() const
{
    return this->plugins_;
}

std::pair<bool, QStringList> PluginController::updateCustomCompletions(
    const QString &query, const QString &fullTextContent, int cursorPosition,
    bool isFirstWord) const
{
    QStringList results;

    for (const auto &[name, anyPlugin] : this->allPlugins())
    {
        const auto *oPl = std::get_if<PluginPtr>(&anyPlugin);
        if (oPl == nullptr)
        {
            continue;
        }

        const auto &pl = *oPl;

        if (!pl->error().isNull() || pl->state_ == nullptr)
        {
            continue;
        }

        auto opt = pl->getCompletionCallback();
        if (opt)
        {
            qCDebug(chatterinoLua)
                << "Processing custom completions from plugin" << name;
            auto &cb = *opt;
            sol::state_view view(pl->state_);
            auto errOrList = lua::tryCall<sol::table>(
                cb,
                toTable(pl->state_, lua::api::CompletionEvent{
                                        .query = query,
                                        .full_text_content = fullTextContent,
                                        .cursor_position = cursorPosition,
                                        .is_first_word = isFirstWord,
                                    }));
            if (!errOrList.has_value())
            {
                qCDebug(chatterinoLua)
                    << "Got error from plugin " << pl->meta.name
                    << " while refreshing tab completion: "
                    << errOrList.error();
                continue;
            }

            auto list = lua::api::CompletionList(*errOrList);
            if (list.hideOthers)
            {
                results = QStringList(list.values.begin(), list.values.end());
                return {true, results};
            }
            results += QStringList(list.values.begin(), list.values.end());
        }
    }

    return {false, results};
}

WebSocketPool &PluginController::webSocketPool()
{
    return this->webSocketPool_;
}

void PluginController::queueChangeNotification()
{
    if (this->changeNotificationQueued)
    {
        return;
    }
    this->changeNotificationQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            this->changeNotificationQueued = false;
            this->onPluginsUpdated.invoke();
        },
        Qt::QueuedConnection);
}
}
#endif
