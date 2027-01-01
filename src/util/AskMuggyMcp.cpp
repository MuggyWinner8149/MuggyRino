// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/AskMuggyMcp.hpp"

#include <QJsonDocument>
#include <QLocalSocket>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>

#include <iostream>

namespace chatterino::askmuggy {
namespace {

using namespace Qt::StringLiterals;

constexpr qsizetype MAX_FRAME = 64 * 1024;
constexpr qsizetype MAX_PEERS = 2;
constexpr int WAIT_MS = 2500;

QByteArray frame(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

QJsonObject result(const QJsonValue &id, const QJsonObject &payload)
{
    return {{"jsonrpc"_L1, "2.0"_L1}, {"id"_L1, id}, {"result"_L1, payload}};
}

QJsonObject error(const QJsonValue &id, int code, const QString &message)
{
    return {
        {"jsonrpc"_L1, "2.0"_L1},
        {"id"_L1, id},
        {"error"_L1, QJsonObject{{"code"_L1, code}, {"message"_L1, message}}}};
}

QJsonObject toolReply(const QString &message, bool failed = false)
{
    return {{"content"_L1, QJsonArray{QJsonObject{{"type"_L1, "text"_L1},
                                                  {"text"_L1, message}}}},
            {"isError"_L1, failed}};
}

ExpectedStr<void> sendPreview(const QString &name, const Plan &plan)
{
    QLocalSocket socket;
    socket.setReadBufferSize(MAX_FRAME);
    socket.connectToServer(name);
    if (!socket.waitForConnected(WAIT_MS))
    {
        return makeUnexpected(
            u"Open Ask Muggy and enable the local connection. Copy its current configuration."_s);
    }

    const auto request = frame(encodePlan(plan));
    if (socket.write(request) != request.size() ||
        (socket.bytesToWrite() > 0 && !socket.waitForBytesWritten(WAIT_MS)))
    {
        return makeUnexpected(u"Could not send the plan to MuggyRino."_s);
    }
    QByteArray bytes;
    for (int i = 0; i < 2 && !socket.canReadLine(); ++i)
    {
        if (!socket.waitForReadyRead(WAIT_MS) && !socket.canReadLine())
        {
            break;
        }
    }
    if (socket.canReadLine())
    {
        bytes = socket.readLine(MAX_FRAME);
    }
    const auto reply = QJsonDocument::fromJson(bytes).object();
    if (!reply.value("ok"_L1).toBool())
    {
        return makeUnexpected(
            reply.value("message"_L1)
                .toString(
                    u"The local connection closed before it could preview the plan."_s));
    }
    return {};
}

QJsonArray tools()
{
    const QJsonObject planSchema{
        {"type"_L1, "object"_L1},
        {"required"_L1, QJsonArray{"summary"_L1, "actions"_L1}},
        {"properties"_L1,
         QJsonObject{{"summary"_L1, QJsonObject{{"type"_L1, "string"_L1}}},
                     {"actions"_L1,
                      QJsonObject{{"type"_L1, "array"_L1},
                                  {"maxItems"_L1, 7},
                                  {"items"_L1,
                                   QJsonObject{{"type"_L1, "object"_L1}}}}}}}};
    const QJsonObject argumentSchema{
        {"type"_L1, "object"_L1},
        {"additionalProperties"_L1, false},
        {"properties"_L1, QJsonObject{{"plan"_L1, planSchema}}},
        {"required"_L1, QJsonArray{"plan"_L1}}};
    return QJsonArray{
        QJsonObject{
            {"name"_L1, "muggyrino_plan_guide"_L1},
            {"description"_L1, "Read the allowed Ask Muggy action types. No "
                               "profile or chat data is returned."},
            {"inputSchema"_L1,
             QJsonObject{{"type"_L1, "object"_L1},
                         {"additionalProperties"_L1, false}}}},
        QJsonObject{{"name"_L1, "muggyrino_preview_plan"_L1},
                    {"description"_L1,
                     "Submit a MuggyRino plan for the user's preview. Get the "
                     "plan guide first. The request does not apply changes."},
                    {"inputSchema"_L1, argumentSchema}}};
}

}  // namespace

McpConnection::McpConnection(QObject *parent)
    : QObject(parent)
{
    this->server_.setSocketOptions(QLocalServer::UserAccessOption);
    this->server_.setMaxPendingConnections(2);
    connect(&this->server_, &QLocalServer::newConnection, this, [this] {
        while (auto *socket = this->server_.nextPendingConnection())
        {
            if (this->server_.findChildren<QLocalSocket *>(
                    QString{}, Qt::FindDirectChildrenOnly).size() > MAX_PEERS)
            {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            socket->setReadBufferSize(MAX_FRAME + 1);
            connect(socket, &QLocalSocket::disconnected, socket,
                    &QObject::deleteLater);
            QTimer::singleShot(WAIT_MS, socket, &QLocalSocket::abort);
            const auto process = [this, socket] {
                if (socket->bytesAvailable() > MAX_FRAME)
                {
                    socket->abort();
                    return;
                }
                if (!socket->canReadLine())
                {
                    return;
                }
                const auto body =
                    QJsonDocument::fromJson(socket->readLine(MAX_FRAME));
                auto plan = decodePlan(body.object());
                const auto accepted =
                    !this->preview_
                        ? ExpectedStr<void>(makeUnexpected(
                              u"The local connection was stopped."_s))
                    : plan ? this->preview_(std::move(*plan))
                           : ExpectedStr<void>(makeUnexpected(plan.error()));
                socket->write(frame(
                    {{"ok"_L1, accepted.has_value()},
                     {"message"_L1, accepted ? QString{} : accepted.error()}}));
                socket->disconnectFromServer();
            };
            connect(socket, &QLocalSocket::readyRead, socket, process);
            process();
        }
    });
}

ExpectedStr<QString> McpConnection::start(Preview preview)
{
    if (this->server_.isListening())
    {
        return this->server_.serverName();
    }
    const auto name =
        u"muggyrino-ai-"_s + QUuid::createUuid().toString(QUuid::Id128);
    if (!this->server_.listen(name))
    {
        return makeUnexpected(
            u"Could not open the local MuggyRino connection."_s);
    }
    this->preview_ = std::move(preview);
    return name;
}

void McpConnection::stop()
{
    this->preview_ = {};
    this->server_.close();
    for (auto *socket : this->server_.findChildren<QLocalSocket *>())
    {
        socket->abort();
    }
}

bool McpConnection::enabled() const
{
    return this->server_.isListening();
}

bool validMcpSession(const QString &name)
{
    static const QRegularExpression format(
        u"\\Amuggyrino-ai-[a-f0-9]{32}\\z"_s);
    return format.match(name).hasMatch();
}

int runMcpConnection(const QString &name)
{
    if (!validMcpSession(name))
    {
        return 2;
    }

    bool ready = false;
    const auto send = [](const QJsonObject &message) {
        const auto bytes = frame(message);
        std::cout.write(bytes.constData(), bytes.size());
        std::cout.flush();
    };

    // Consume newline-delimited UTF-8 without allocating an unbounded line.
    QByteArray bytes;
    bool oversized = false;
    for (char c; std::cin.get(c);)
    {
        if (c != '\n')
        {
            if (bytes.size() < MAX_FRAME)
            {
                bytes.append(c);
            }
            else
            {
                oversized = true;
            }
            continue;
        }

        const auto item =
            oversized ? QJsonDocument{} : QJsonDocument::fromJson(bytes);
        bytes.clear();
        oversized = false;
        if (!item.isObject())
        {
            send(error(QJsonValue::Null, -32700,
                       u"Invalid or oversized request."_s));
            continue;
        }
        const auto request = item.object();
        const auto id = request.value("id"_L1);
        const auto method = request.value("method"_L1).toString();
        const auto params = request.value("params"_L1).toObject();
        if (id.isUndefined())
        {
            continue;  // Notifications have no response.
        }
        if ((!id.isString() && !id.isDouble()) ||
            request.value("jsonrpc"_L1).toString() != u"2.0" ||
            method.isEmpty())
        {
            send(error(QJsonValue::Null, -32600,
                       u"Invalid JSON-RPC request."_s));
            continue;
        }
        if (method == u"initialize" && !ready)
        {
            const auto requested =
                params.value("protocolVersion"_L1).toString();
            const auto version =
                requested == u"2025-06-18" ? requested : u"2025-11-25"_s;
            send(result(
                id, {{"protocolVersion"_L1, version},
                     {"serverInfo"_L1, QJsonObject{{"name"_L1, "ask-muggy"_L1},
                                                   {"version"_L1, "1.0"_L1}}},
                     {"capabilities"_L1,
                      QJsonObject{{"tools"_L1, QJsonObject{}}}}}));
            ready = true;
        }
        else if (method == u"ping")
        {
            send(result(id, {}));
        }
        else if (ready && method == u"tools/list")
        {
            send(result(id, {{"tools"_L1, tools()}}));
        }
        else if (ready && method == u"tools/call")
        {
            const auto tool = params.value("name"_L1).toString();
            if (tool == u"muggyrino_plan_guide")
            {
                send(result(id, toolReply(instructions())));
            }
            else if (tool == u"muggyrino_preview_plan")
            {
                auto plan = decodePlan(params.value("arguments"_L1)
                                           .toObject()
                                           .value("plan"_L1)
                                           .toObject());
                const auto accepted =
                    plan ? sendPreview(name, *plan)
                         : ExpectedStr<void>(makeUnexpected(plan.error()));
                send(result(
                    id,
                    toolReply(
                        accepted
                            ? u"Plan preview is ready in Ask Muggy. The user can review and apply it."_s
                            : accepted.error(),
                        !accepted)));
            }
            else
            {
                send(error(id, -32602, u"Unknown MuggyRino tool."_s));
            }
        }
        else
        {
            send(error(
                id, -32601,
                u"Method unavailable. Initialize the connection first."_s));
        }
    }
    return 0;
}

}  // namespace chatterino::askmuggy
