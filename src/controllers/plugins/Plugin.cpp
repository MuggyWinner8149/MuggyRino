// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#ifdef CHATTERINO_HAVE_PLUGINS
#    include "controllers/plugins/Plugin.hpp"

#    include "Application.hpp"
#    include "common/QLogging.hpp"
#    include "controllers/commands/CommandController.hpp"
#    include "controllers/plugins/PluginPermission.hpp"
#    include "controllers/plugins/SignalCallback.hpp"

#    include <lauxlib.h>
#    include <lua.h>
#    include <QLoggingCategory>
#    include <QUrl>
#    include <sol/sol.hpp>

#    include <algorithm>
#    include <QCryptographicHash>
#    include <QFile>
#    include <QFileInfo>
#    include <unordered_map>
#    include <unordered_set>

namespace chatterino {

int Plugin::loadLuaFile(lua_State *state, const QString &filename, const char *mode)
{
    const auto absolutePath = QFileInfo(filename).canonicalFilePath();
    if (this->approvedFiles_.isEmpty())
    {
        return luaL_loadfilex(state, filename.toUtf8().constData(), mode);
    }

    const auto relative = QDir(this->loadDirectory_.canonicalPath())
                              .relativeFilePath(absolutePath);
    const auto expected = this->approvedFiles_.value(relative).toString();
    QFile file(absolutePath);
    constexpr qint64 MAX_SCRIPT_BYTES = 128 * 1024 * 1024;
    if (absolutePath.isEmpty() || expected.isEmpty() ||
        !file.open(QIODevice::ReadOnly) || file.size() > MAX_SCRIPT_BYTES)
    {
        lua_pushliteral(state, "This file needs plug-in review in MuggyRino Settings.");
        return LUA_ERRFILE;
    }
    auto contents = file.read(MAX_SCRIPT_BYTES + 1);
    const auto digest =
        QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex();
    if (!file.atEnd() || file.error() != QFileDevice::NoError ||
        contents.size() > MAX_SCRIPT_BYTES || digest != expected.toLatin1())
    {
        lua_pushliteral(state, "This file changed. Review the plug-in in MuggyRino Settings.");
        return LUA_ERRFILE;
    }

    // Match Lua's file loader for UTF-8 BOMs and a leading interpreter line.
    if (contents.startsWith("\xEF\xBB\xBF"))
    {
        contents.remove(0, 3);
    }
    if (contents.startsWith('#'))
    {
        const auto firstNewline = contents.indexOf('\n');
        contents = firstNewline >= 0 ? contents.mid(firstNewline) : QByteArray{};
    }
    const auto chunkName = '@' + absolutePath.toUtf8();
    return luaL_loadbufferx(state, contents.constData(), contents.size(),
                            chunkName.constData(), mode);
}

bool Plugin::registerCommand(const QString &name,
                             sol::protected_function function)
{
    if (this->ownedCommands.find(name) != this->ownedCommands.end())
    {
        return false;
    }

    auto ok = getApp()->getCommands()->registerPluginCommand(name);
    if (!ok)
    {
        return false;
    }
    this->ownedCommands.emplace(name, std::move(function));
    return true;
}

std::unordered_set<QString> Plugin::listRegisteredCommands()
{
    std::unordered_set<QString> out;
    for (const auto &[name, _] : this->ownedCommands)
    {
        out.insert(name);
    }
    return out;
}

lua::SignalCallback Plugin::createCallback(sol::main_protected_function pfn)
{
    return {this->selfRef_.weak(), std::move(pfn)};
}

Plugin::~Plugin()
{
    this->onUnloaded();

    for (auto *timer : this->activeTimeouts)
    {
        QObject::disconnect(timer, nullptr, nullptr, nullptr);
        timer->deleteLater();
    }
    this->selfRef_.destroy();
    this->httpRequests.clear();
    qCDebug(chatterinoLua) << "Destroyed" << this->activeTimeouts.size()
                           << "timers for plugin" << this->id
                           << "while destroying the object";
    this->activeTimeouts.clear();
    if (this->state_ != nullptr)
    {

        this->ownedCommands.clear();
        this->callbacks.clear();
        lua_close(this->state_);
    }
    assert(this->ownedCommands.empty() &&
           "This must be empty or destructor of sol::protected_function would "
           "explode malloc structures later");
    assert(this->callbacks.empty() &&
           "This must be empty or destructor of sol::protected_function would "
           "explode malloc structures later");
}

lua::PluginWeakRef Plugin::weakRef() const
{
    return this->selfRef_.weak();
}

int Plugin::addTimeout(QTimer *timer)
{
    this->activeTimeouts.push_back(timer);
    return ++this->lastTimerId;
}

void Plugin::removeTimeout(QTimer *timer)
{
    for (auto it = this->activeTimeouts.begin();
         it != this->activeTimeouts.end(); ++it)
    {
        if (*it == timer)
        {
            this->activeTimeouts.erase(it);
            break;
        }
    }
}

bool Plugin::hasFSPermissionFor(bool write, const QString &path)
{
    auto canon = QUrl(this->dataDirectory().absolutePath() + "/");
    if (!canon.isParentOf(path))
    {
        return false;
    }

    using PType = PluginPermission::Type;
    auto typ = write ? PType::FilesystemWrite : PType::FilesystemRead;

    return std::ranges::any_of(this->meta.permissions, [=](const auto &p) {
        return p.type == typ;
    });
}

bool Plugin::hasHTTPPermissionFor(const QUrl &url)
{
    auto proto = url.scheme();
    if (proto != "http" && proto != "https")
    {
        qCWarning(chatterinoLua).nospace()
            << "Plugin " << this->id << " (" << this->meta.name
            << ") is trying to use a non-http protocol";
        return false;
    }

    return std::ranges::any_of(this->meta.permissions, [](const auto &p) {
        return p.type == PluginPermission::Type::Network;
    });
}

void Plugin::log(lua_State *L, lua::api::LogLevel level, QDebug stream,
                 const sol::variadic_args &args)
{
    stream.noquote();
    stream << "[" + this->id + ":" + this->meta.name + "]";
    QString fullMessage;
    for (const auto &arg : args)
    {
        auto s = lua::toString(L, arg.stack_index());
        stream << s;

        if (!fullMessage.isEmpty())
        {
            fullMessage.append(' ');
        }
        fullMessage.append(s);

        lua_pop(L, 1);
    }

    this->onLog(level, fullMessage);
}

sol::state_view Plugin::state()
{
    return {this->state_};
}

bool Plugin::hasNetworkPermission() const
{
    return std::ranges::any_of(this->meta.permissions, [](const auto &p) {
        return p.type == PluginPermission::Type::Network;
    });
}

}
#endif
