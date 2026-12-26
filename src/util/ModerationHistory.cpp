// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "util/ModerationHistory.hpp"

#include "Application.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/kick/KickChannel.hpp"
#include "providers/kick/KickChatServer.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/Paths.hpp"
#include "widgets/dialogs/MoltorinoDialogTheme.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLockFile>
#include <QPushButton>
#include <QSaveFile>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>

namespace chatterino::moderationhistory {
namespace {

constexpr qsizetype MAX_ACTIONS = 500;
constexpr qint64 MAX_FILE_BYTES = 512 * 1024;

QString filePath(const QString &directory)
{
    const QFileInfo root(directory);
    return root.isDir() && !root.isSymLink()
               ? QDir(directory).filePath(QStringLiteral("moderation-history.json"))
               : QString{};
}

std::optional<QJsonArray> readActions(const QString &path)
{
    if (path.isEmpty())
    {
        return {};
    }
    const QFileInfo info(path);
    if (info.isSymLink())
    {
        return {};
    }
    if (!info.exists())
    {
        return QJsonArray{};
    }
    QFile file(path);
    if (!info.isFile() || file.size() > MAX_FILE_BYTES ||
        !file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    const auto bytes = file.read(MAX_FILE_BYTES + 1);
    const auto doc = QJsonDocument::fromJson(bytes);
    if (bytes.size() > MAX_FILE_BYTES || !file.atEnd() || !doc.isArray())
    {
        return {};
    }
    return doc.array();
}

QString roomKey(const QString &platform, const QString &id)
{
    return platform + u'\n' + id;
}

QString roomKey(const QJsonObject &row)
{
    return roomKey(row.value("platform").toString(),
                   row.value("roomID").toString());
}

QString selectedRoom(const std::shared_ptr<Channel> &channel)
{
    if (const auto twitch = std::dynamic_pointer_cast<TwitchChannel>(channel))
    {
        return roomKey(QStringLiteral("Twitch"), twitch->roomId());
    }
    if (const auto kick = std::dynamic_pointer_cast<KickChannel>(channel))
    {
        return roomKey(QStringLiteral("Kick"), QString::number(kick->userID()));
    }
    return {};
}

Action baseAction(const QString &platform, QString verb, const QString &id)
{
    auto *app = tryGetApp();
    if (!app || app->isTest() || isAppAboutToQuit())
    {
        return {};
    }
    return {app->getPaths().miscDirectory, platform, id,
            id.isEmpty() ? QObject::tr("Unknown room") : id,
            QObject::tr("Unknown account"), std::move(verb),
            QDateTime::currentDateTimeUtc()};
}

}  // namespace

Action twitch(QString verb, const QString &roomID, const QString &actorID)
{
    auto result = baseAction(QStringLiteral("Twitch"), std::move(verb), roomID);
    if (result.directory.isEmpty())
    {
        return result;
    }
    auto *app = getApp();
    const auto account = app->getAccounts()->twitch.getCurrent();
    if (account && !account->isAnon() &&
        (actorID.isEmpty() || account->getUserId() == actorID))
    {
        result.account = account->getUserName();
    }
    else if (!actorID.isEmpty())
    {
        result.account = actorID;
    }
    if (!roomID.isEmpty())
    {
        app->getTwitch()->forEachChannel([&](const auto &channel) {
            if (const auto room = std::dynamic_pointer_cast<TwitchChannel>(channel);
                room && room->roomId() == roomID)
            {
                result.room = room->getName();
            }
        });
    }
    return result;
}

Action twitchWithToken(QString verb, const QString &roomID,
                       const QString &oauthToken)
{
    auto result = twitch(std::move(verb), roomID);
    if (!result.directory.isEmpty())
    {
        result.account = MoltorinoAuth::accountNameForToken(oauthToken);
        if (result.account.isEmpty())
        {
            result.account = QObject::tr("Unknown account");
        }
    }
    return result;
}

Action kick(QString verb, quint64 broadcasterID)
{
    auto result = baseAction(QStringLiteral("Kick"), std::move(verb),
                             QString::number(broadcasterID));
    if (result.directory.isEmpty())
    {
        return result;
    }
    auto *app = getApp();
    const auto account = app->getAccounts()->kick.current();
    if (account && !account->isAnonymous())
    {
        result.account = account->username();
    }
    if (auto *server = app->getKickChatServer())
    {
        server->forEachChannel([&](KickChannel &room) {
            if (room.userID() == broadcasterID)
            {
                result.room = room.getName();
            }
        });
    }
    return result;
}

void record(const Action &action, bool succeeded)
{
    const auto path = filePath(action.directory);
    if (path.isEmpty())
    {
        return;
    }
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(30))
    {
        qCWarning(chatterinoHelper) << "Moderation history is in use";
        return;
    }
    auto rows = readActions(path);
    if (!rows)
    {
        qCWarning(chatterinoHelper) << "Could not read moderation history";
        return;
    }
    while (rows->size() >= MAX_ACTIONS)
    {
        rows->removeFirst();
    }
    // Keep request contents, moderation reasons, and credential data out of history.
    rows->append(QJsonObject{
        {"time", action.time.toString(Qt::ISODateWithMs)},
        {"platform", action.platform.left(20)},
        {"roomID", action.roomID.left(128)},
        {"room", action.room.left(128)},
        {"account", action.account.left(128)},
        {"action", action.verb.left(128)},
        {"succeeded", succeeded},
    });
    const auto bytes = QJsonDocument(*rows).toJson(QJsonDocument::Compact);
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) ||
        !output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        output.write(bytes) != bytes.size() || !output.commit())
    {
        qCWarning(chatterinoHelper) << "Could not save moderation history";
    }
}

void show(QWidget *parent, const std::shared_ptr<Channel> &channel)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QObject::tr("Mod action history"));
    dialog->resize(735, 390);
    auto *layout = new QVBoxLayout(dialog);
    auto *scope = new QComboBox(dialog);
    scope->setAccessibleName(QObject::tr("Filter moderation history by room"));
    layout->addWidget(scope);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *table = new QTableWidget(0, 5, dialog);
    table->setHorizontalHeaderLabels({QObject::tr("Time"), QObject::tr("Room"),
                                      QObject::tr("Account"), QObject::tr("Action"),
                                      QObject::tr("Result")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto *header = table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->resizeSection(0, 145);
    header->resizeSection(1, 170);
    header->resizeSection(2, 120);
    header->resizeSection(3, 155);
    header->setStretchLastSection(true);
    layout->addWidget(table, 1);

    const auto rows = readActions(filePath(getApp()->getPaths().miscDirectory));
    scope->addItem(QObject::tr("All rooms"), QString{});
    if (rows)
    {
        for (const auto &value : *rows)
        {
            const auto row = value.toObject();
            const auto key = roomKey(row);
            if (scope->findData(key) < 0)
            {
                scope->addItem(row.value("platform").toString() + QStringLiteral(" · ") +
                                   row.value("room").toString(),
                               key);
            }
        }
    }
    scope->setCurrentIndex(std::max(0, scope->findData(selectedRoom(channel))));
    const auto populate = [rows, scope, table, status] {
        table->setRowCount(0);
        if (!rows)
        {
            status->setText(QObject::tr("The saved history could not be read."));
            return;
        }
        const auto room = scope->currentData().toString();
        for (qsizetype i = rows->size(); i > 0; --i)
        {
            const auto row = rows->at(i - 1).toObject();
            if (row.isEmpty() || (!room.isEmpty() && roomKey(row) != room))
            {
                continue;
            }
            const auto time = QDateTime::fromString(row.value("time").toString(),
                                                     Qt::ISODateWithMs);
            const QStringList cells{
                time.toLocalTime().toString(QStringLiteral("MMM d, HH:mm:ss")),
                row.value("platform").toString() + QStringLiteral(" · ") +
                    row.value("room").toString(),
                row.value("account").toString(),
                row.value("action").toString(),
                row.value("succeeded").toBool() ? QObject::tr("Succeeded")
                                                   : QObject::tr("Failed"),
            };
            const int index = table->rowCount();
            table->insertRow(index);
            for (int column = 0; column < cells.size(); ++column)
            {
                auto *cell = new QTableWidgetItem(cells[column]);
                cell->setToolTip(cells[column].toHtmlEscaped());
                table->setItem(index, column, cell);
            }
        }
        status->setText(table->rowCount() ? QObject::tr("Actions taken from this profile")
                                          : QObject::tr("No actions recorded for this room."));
    };
    QObject::connect(scope, &QComboBox::currentIndexChanged, dialog, populate);
    populate();
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    QObject::connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(close);
    installMoltorinoDialogTheme(dialog);
    dialog->show();
}

}  // namespace chatterino::moderationhistory
