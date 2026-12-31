// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>
#include <utility>

namespace chatterino::askmuggy {

enum class Provider { OpenAI, Claude, Gemini, Compatible, ChatGPT };

struct Connection {
    Provider provider = Provider::OpenAI;
    QString model;
    QUrl endpoint;
};

enum class ActionKind {
    Appearance,
    Workspace,
    Filter,
    Dashboard,
    DraftReply,
    PluginDraft,
    Workshop
};

struct Action {
    ActionKind kind;
    QJsonObject fields;
};

struct Plan {
    QString summary;
    QList<Action> actions;
};

struct Request {
    QUrl url;
    QByteArray body;
    QList<std::pair<QByteArray, QByteArray>> headers;
};

QString providerName(Provider provider);
QUrl defaultEndpoint(Provider provider);
bool needsKey(Provider provider);
ExpectedStr<Connection> validateConnection(Connection connection,
                                           bool requireModel = true);
QString keySlot(const Connection &connection, const QString &profile);
QJsonObject encodeConnection(const Connection &connection);
Connection decodeConnection(const QJsonObject &object);

QString instructions();
ExpectedStr<Plan> parsePlan(QString text);
ExpectedStr<Plan> decodePlan(const QJsonObject &object);
QJsonObject encodePlan(const Plan &plan);
QString describe(const Action &action);

ExpectedStr<Request> buildRequest(const Connection &connection,
                                  const QString &key, const QString &prompt,
                                  const QJsonArray &publicChat);
ExpectedStr<Request> modelsRequest(const Connection &connection,
                                   const QString &key);
ExpectedStr<QStringList> readModels(Provider provider,
                                    const QByteArray &response);
ExpectedStr<QString> readReply(Provider provider, const QByteArray &response);

struct Recipe {
    QString name;
    Plan plan;
};

ExpectedStr<QList<Recipe>> readRecipes(const QString &profile);
ExpectedStr<void> saveRecipe(const QString &profile, const Recipe &recipe);
ExpectedStr<void> removeRecipe(const QString &profile, const QString &name);
Connection readConnection(const QString &profile,
                          std::optional<Provider> provider = {});
ExpectedStr<void> saveConnection(const QString &profile,
                                 const Connection &connection);

}  // namespace chatterino::askmuggy
