// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QString>
#include <QtTypes>

#include <memory>
#include <utility>

class QWidget;

namespace chatterino {
class Channel;

namespace moderationhistory {

struct Action {
    QString directory;
    QString platform;
    QString roomID;
    QString room;
    QString account;
    QString verb;
    QDateTime time;
};

Action twitch(QString verb, const QString &roomID, const QString &actorID = {});
Action twitchWithToken(QString verb, const QString &roomID,
                       const QString &oauthToken);
Action kick(QString verb, quint64 broadcasterID);
void record(const Action &action, bool succeeded);
void show(QWidget *parent, const std::shared_ptr<Channel> &channel = {});

template <typename Success, typename Failure>
void track(const Action &action, Success &success, Failure &failure)
{
    if (action.directory.isEmpty())
    {
        return;
    }
    success = [action, callback = std::move(success)](auto &&...args) {
        record(action, true);
        if (callback)
        {
            callback(std::forward<decltype(args)>(args)...);
        }
    };
    failure = [action, callback = std::move(failure)](auto &&...args) {
        record(action, false);
        if (callback)
        {
            callback(std::forward<decltype(args)>(args)...);
        }
    };
}

}  // namespace moderationhistory
}  // namespace chatterino
