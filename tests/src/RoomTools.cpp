// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "common/Channel.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/Command.hpp"
#include "controllers/commands/CommandController.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "messages/Message.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "singletons/helper/LoggingChannel.hpp"
#include "singletons/Logging.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "util/LocalHistorySearch.hpp"
#include "util/ModerationHistory.hpp"
#include "widgets/dialogs/ChatMessageStyleDialog.hpp"
#include "widgets/dialogs/ChatTriageTools.hpp"
#include "widgets/dialogs/RoomToolsDialog.hpp"
#include "widgets/dialogs/SavedMessagesDialog.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitHeader.hpp"
#include "widgets/splits/SplitInput.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>

using namespace chatterino;

namespace {

class ProfileTestStreamerMode final : public DisabledStreamerMode
{
public:
    bool isEnabled() const override
    {
        return this->enabled_;
    }

    void setEnabled(bool enabled)
    {
        this->enabled_ = enabled;
        Q_EMIT this->changed(enabled);
    }

private:
    bool enabled_ = false;
};

class RoomProfileApp final : public mock::BaseApplication
{
public:
    explicit RoomProfileApp(const QString &directory)
    {
        this->paths_.miscDirectory = directory;
    }

    IStreamerMode *getStreamerMode() override
    {
        return &this->profileStreamerMode;
    }

    ProfileTestStreamerMode profileStreamerMode;
};

class RoomSplitApp final : public mock::BaseApplication
{
public:
    explicit RoomSplitApp(const QString &directory)
        : windows(this->args, this->paths_, this->settings, this->theme,
                  this->fonts)
        , commands(this->paths_)
    {
        this->paths_.miscDirectory = directory;
    }

    HotkeyController *getHotkeys() override
    {
        return &this->hotkeys;
    }
    WindowManager *getWindows() override
    {
        return &this->windows;
    }
    AccountController *getAccounts() override
    {
        return &this->accounts;
    }
    CommandController *getCommands() override
    {
        return &this->commands;
    }
    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }
    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

private:
    HotkeyController hotkeys;
    WindowManager windows;
    AccountController accounts;
    CommandController commands;
    mock::EmoteController emotes;
    mock::MockTwitchIrcServer twitch;
};

QPushButton *namedButton(QWidget &parent, const QString &text)
{
    for (auto *button : parent.findChildren<QPushButton *>())
    {
        if (button->text() == text)
        {
            return button;
        }
    }
    return nullptr;
}

}  // namespace

TEST(RoomToolsTest, RecordedChatPagesStopAtLiveMessagesAndStayInTheirRoom)
{
    const QTemporaryDir logs;
    ASSERT_TRUE(logs.isValid());
    const auto writeLog = [&](const QString &folder, const QString &name,
                              const QByteArray &bytes) {
        ASSERT_TRUE(QDir(logs.path()).mkpath(folder));
        QFile file(logs.filePath(folder + u'/' + name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        ASSERT_EQ(file.write(bytes), bytes.size());
    };
    const QString room = QStringLiteral("Twitch/Channels/fixture");
    writeLog(room, QStringLiteral("fixture-2026-12-24.log"),
             "[21:00:00] alice: older\n");
    QByteArray history = "# Start logging at 2026-12-25 00:00:00 UTC\n";
    for (int i = 0; i < 205; ++i)
    {
        history += "[10:00:00] alice: archived " + QByteArray::number(i) + '\n';
    }
    history += "a line without a timestamp\n";
    history += "[11:00:00] alice: earliest live\n";
    history += "[11:01:00] bob: later live\n";
    writeLog(room, QStringLiteral("fixture-2026-12-25.log"), history);
    writeLog(QStringLiteral("Twitch/Channels/fixture2"),
             QStringLiteral("fixture2-2026-12-25.log"),
             "[09:00:00] bob: another room\n");

    const localhistory::Query query{
        .directory = logs.path(),
        .channel = QStringLiteral("fixture"),
        .platform = QStringLiteral("Twitch"),
        .timestampFormat = QStringLiteral("hh:mm:ss"),
    };
    const auto boundary = QDateTime::fromString(
        QStringLiteral("2026-12-25T11:00:00Z"), Qt::ISODate);
    const auto recent = localhistory::readEarlierArchivePage(query, boundary, {});
    EXPECT_TRUE(recent.error.isEmpty());
    ASSERT_TRUE(recent.earlier);
    EXPECT_TRUE(recent.skippedUntimedLines);
    EXPECT_EQ(recent.date, QDate(2026, 12, 25));
    ASSERT_EQ(recent.lines.size(), 197);
    EXPECT_EQ(recent.lines.front(), QStringLiteral("[10:00:00] alice: archived 8"));
    EXPECT_EQ(recent.lines.back(), QStringLiteral("[10:00:00] alice: archived 204"));

    ASSERT_EQ(recent.timestamps.size(), recent.lines.size());
    EXPECT_EQ(recent.timestamps.back().time(), QTime(10, 0));
    const auto resume = localhistory::readEarlierArchivePage(query, boundary, {}, true);
    EXPECT_EQ(resume.lines.back(), QStringLiteral("[11:00:00] alice: earliest live"));
    EXPECT_EQ(resume.timestamps.back(), boundary);

    const auto middle =
        localhistory::readEarlierArchivePage(query, boundary, recent.earlier);
    ASSERT_TRUE(middle.earlier);
    EXPECT_EQ(middle.date, recent.date);
    ASSERT_EQ(middle.lines.size(), 8);
    EXPECT_EQ(middle.lines.back(), QStringLiteral("[10:00:00] alice: archived 7"));
    const auto first =
        localhistory::readEarlierArchivePage(query, boundary, middle.earlier);
    EXPECT_EQ(first.date, QDate(2026, 12, 24));
    EXPECT_EQ(first.lines, QStringList{QStringLiteral("[21:00:00] alice: older")});
    EXPECT_FALSE(first.earlier);
}

TEST(RoomToolsTest, RecordedChatReadsForwardFromACompleteRowWithoutRepeatingIt)
{
    const QTemporaryDir logs;
    ASSERT_TRUE(logs.isValid());
    const auto folder =
        logs.filePath(QStringLiteral("Twitch/Channels/fixture"));
    ASSERT_TRUE(QDir().mkpath(folder));
    const QByteArray before = "[10:19:59] alice: Previous batch\n";
    const QByteArray bookmark = "[10:20:00] alice: Bookmarked row\n";
    const QByteArray later = "[10:20:00] bob: Next row at the same second\n"
                             "[10:21:00] alice: Newer archive row\n";
    QFile file(QDir(folder).filePath(QStringLiteral("fixture-2026-12-25.log")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_GT(file.write(before + bookmark + later +
                         "[10:21:50] alice: Unfinished row"),
              0);
    file.close();
    QFile next(QDir(folder).filePath(QStringLiteral("fixture-2026-12-26.log")));
    ASSERT_TRUE(next.open(QIODevice::WriteOnly));
    ASSERT_GT(next.write("[09:00:00] alice: Next day\n"
                         "[10:00:00] alice: Already in live chat\n"),
              0);
    next.close();

    const localhistory::Query query{
        .directory = logs.path(),
        .channel = QStringLiteral("fixture"),
        .platform = QStringLiteral("Twitch"),
        .timestampFormat = QStringLiteral("hh:mm:ss"),
    };
    const auto start = QDateTime::fromString(
        QStringLiteral("2026-12-25T10:20:00Z"), Qt::ISODate);
    const auto live = QDateTime::fromString(
        QStringLiteral("2026-12-26T10:00:00Z"), Qt::ISODate);
    const auto initial = localhistory::readEarlierArchivePage(
        query, start,
        localhistory::ArchiveCursor{start.date(),
                                    before.size() + bookmark.size()},
        true);
    ASSERT_EQ(initial.lines.size(), 2);
    ASSERT_TRUE(initial.later);
    EXPECT_EQ(initial.lines.back(), QString::fromUtf8(bookmark).trimmed());
    EXPECT_EQ(initial.spans.back().end, before.size() + bookmark.size());

    const auto resumed =
        localhistory::readLaterArchivePage(query, live, *initial.later);
    EXPECT_EQ(resumed.lines, QString::fromUtf8(later).trimmed().split(u'\n'));
    ASSERT_TRUE(resumed.later);
    const auto nextDay =
        localhistory::readLaterArchivePage(query, live, *resumed.later);
    EXPECT_EQ(nextDay.lines,
              QStringList{QStringLiteral("[09:00:00] alice: Next day")});
    EXPECT_FALSE(nextDay.later);
}

TEST(RoomToolsTest, PersonalInboxLoadsUnreadEntriesAndRemovesReadItemsOnSave)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto path = profile.filePath(QStringLiteral("personal-inbox-unread.json"));
    {
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        const QByteArray saved = R"([{"platform":"Twitch","channel":"fixture",
                                       "author":"viewer","text":"Unread sample",
                                       "id":"only-this-message","reason":"Replies",
                                       "accent":"#2ea0bc","sentAt":"2026-12-30T19:05:00.000Z"}])";
        ASSERT_EQ(file.write(saved), saved.size());
    }

    RoomProfileApp app(profile.path());
    QWidget parent;
    showPersonalInbox(&parent);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    QListWidget *inboxList = nullptr;
    for (auto *list : dialog->findChildren<QListWidget *>())
    {
        if (list->accessibleName() == QStringLiteral("Inbox messages"))
        {
            inboxList = list;
        }
    }
    ASSERT_NE(inboxList, nullptr);
    ASSERT_EQ(inboxList->count(), 1);
    EXPECT_TRUE(inboxList->item(0)->text().contains(QStringLiteral("Unread sample")));
    EXPECT_FALSE(inboxList->item(0)->icon().isNull());
    auto *unreadOnly = dialog->findChild<QCheckBox *>();
    ASSERT_NE(unreadOnly, nullptr);
    EXPECT_EQ(unreadOnly->text(), QStringLiteral("Only unread"));
    unreadOnly->setChecked(true);
    inboxList->setCurrentRow(0);
    auto *mark = namedButton(*dialog, QStringLiteral("Mark read"));
    ASSERT_NE(mark, nullptr);
    ASSERT_TRUE(mark->isEnabled());
    mark->click();

    QElapsedTimer wait;
    wait.start();
    QByteArray contents;
    while (wait.elapsed() < 3500)
    {
        QCoreApplication::processEvents();
        QFile file(path);
        if (file.open(QIODevice::ReadOnly))
        {
            contents = file.readAll();
            if (contents == "[]")
            {
                break;
            }
        }
        QThread::msleep(20);
    }
    EXPECT_EQ(contents, QByteArray("[]"));
    EXPECT_EQ(inboxList->count(), 1);
    EXPECT_TRUE(inboxList->item(0)->isHidden());
    unreadOnly->setChecked(false);
    EXPECT_FALSE(inboxList->item(0)->isHidden());
    inboxList->setCurrentRow(0);
    EXPECT_EQ(mark->text(), QStringLiteral("Mark unread"));
    dialog->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

TEST(RoomToolsTest, InboxRuleSnoozeAndColorSurviveReloadAndKeepExistingMatches)
{
    QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto rulePath = profile.filePath(QStringLiteral("personal-inbox-rules.json"));
    const auto color = QStringLiteral("#2ea0bc");
    {
        QFile file(rulePath);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        const QByteArray bytes = QJsonDocument(QJsonArray{QJsonObject{
            {QStringLiteral("name"), QStringLiteral("My room")},
            {QStringLiteral("platform"), QStringLiteral("Twitch")},
            {QStringLiteral("channel"), QStringLiteral("fixture")},
            {QStringLiteral("event"), 0},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("accent"), color},
            {QStringLiteral("snoozedUntil"),
             QDateTime::currentDateTimeUtc().addSecs(900).toString(Qt::ISODateWithMs)},
        }}).toJson();
        ASSERT_EQ(file.write(bytes), bytes.size());
    }
    RoomSplitApp app(profile.path());
    QWidget parent;
    showPersonalInbox(&parent);
    auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    QListWidget *rules = nullptr;
    QListWidget *entries = nullptr;
    for (auto *list : dialog->findChildren<QListWidget *>())
    {
        if (list->accessibleName() == QStringLiteral("Inbox rules"))
        {
            rules = list;
        }
        if (list->accessibleName() == QStringLiteral("Inbox messages"))
        {
            entries = list;
        }
    }
    ASSERT_NE(rules, nullptr);
    ASSERT_NE(entries, nullptr);
    ASSERT_EQ(rules->count(), 1);
    EXPECT_TRUE(rules->item(0)->text().contains(QStringLiteral("snoozed until")));
    EXPECT_FALSE(rules->item(0)->icon().isNull());

    Split split(nullptr);
    auto channel = std::make_shared<Channel>(QStringLiteral("fixture"), Channel::Type::Twitch);
    split.setChannel(IndirectChannel(channel));
    const auto observe = [&split](const QString &id) {
        auto message = std::make_shared<Message>();
        message->id = id;
        message->channelName = QStringLiteral("fixture");
        message->loginName = QStringLiteral("viewer");
        message->messageText = QStringLiteral("Public replay sample");
        message->serverReceivedTime = QDateTime::currentDateTimeUtc();
        observePersonalInbox(&split, message, {});
    };
    observe(QStringLiteral("while-snoozed"));
    EXPECT_EQ(entries->count(), 0);

    auto *tabs = dialog->findChild<QTabWidget *>();
    ASSERT_NE(tabs, nullptr);
    tabs->setCurrentIndex(1);
    auto *button = namedButton(*dialog, QStringLiteral("Snooze rule"));
    ASSERT_NE(button, nullptr);
    ASSERT_NE(button->menu(), nullptr);
    const auto action = [button](const QString &label) -> QAction * {
        for (auto *item : button->menu()->actions())
        {
            if (item->text() == label)
            {
                return item;
            }
        }
        return nullptr;
    };
    const auto read = [&] {
        QFile file(rulePath);
        if (!file.open(QIODevice::ReadOnly))
        {
            return QJsonObject{};
        }
        const auto values = QJsonDocument::fromJson(file.readAll()).array();
        return values.at(0).toObject();
    };
    auto *resume = action(QStringLiteral("Resume collecting"));
    ASSERT_NE(resume, nullptr);
    resume->trigger();
    EXPECT_TRUE(read().value(QStringLiteral("snoozedUntil")).toString().isEmpty());
    EXPECT_EQ(read().value(QStringLiteral("accent")).toString(), color);
    observe(QStringLiteral("after-resume"));
    ASSERT_EQ(entries->count(), 1);
    EXPECT_FALSE(entries->item(0)->icon().isNull());

    auto *hour = action(QStringLiteral("1 hour"));
    ASSERT_NE(hour, nullptr);
    hour->trigger();
    const auto until = QDateTime::fromString(
        read().value(QStringLiteral("snoozedUntil")).toString(), Qt::ISODateWithMs);
    EXPECT_GT(QDateTime::currentDateTimeUtc().secsTo(until), 3500);
    EXPECT_EQ(read().value(QStringLiteral("accent")).toString(), color);
    observe(QStringLiteral("after-second-snooze"));
    EXPECT_EQ(entries->count(), 1);

    QElapsedTimer wait;
    wait.start();
    const auto unreadPath = profile.filePath(QStringLiteral("personal-inbox-unread.json"));
    while (wait.elapsed() < 3500 && !QFileInfo::exists(unreadPath))
    {
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    QFile unread(unreadPath);
    ASSERT_TRUE(unread.open(QIODevice::ReadOnly));
    const auto records = QJsonDocument::fromJson(unread.readAll()).array();
    ASSERT_EQ(records.size(), 1);
    EXPECT_EQ(records.at(0).toObject().value(QStringLiteral("accent")).toString(), color);
    dialog->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

TEST(RoomToolsTest, LogWorkerPreservesOrderAndDrainsWhenDirectoryChanges)
{
    const QTemporaryDir firstDirectory;
    const QTemporaryDir secondDirectory;
    ASSERT_TRUE(firstDirectory.isValid());
    ASSERT_TRUE(secondDirectory.isValid());
    RoomProfileApp app(firstDirectory.path());
    app.settings.logPath = firstDirectory.path();
    app.settings.enableLogging = true;
    app.settings.logTimestampFormat = QStringLiteral("Disable");
    const auto channel = QStringLiteral("fixture");
    const auto platform = QStringLiteral("Twitch");
    {
        Logging logging(app.settings);
        for (int i = 0; i < 1100; ++i)
        {
            auto message = std::make_shared<Message>();
            message->loginName = QStringLiteral("fixture_user");
            message->messageText = QString::number(i);
            logging.addMessage(channel, message, platform, {});
        }
        app.settings.logPath = secondDirectory.path();
        auto last = std::make_shared<Message>();
        last->loginName = QStringLiteral("fixture_user");
        last->messageText = QStringLiteral("after the directory change");
        logging.addMessage(channel, last, platform, {});
    }
    const auto read = [&](const QTemporaryDir &directory) {
        QFile file(directory.filePath(
            QStringLiteral("Twitch/Channels/fixture/fixture-%1.log")
                .arg(QDate::currentDate().toString(Qt::ISODate))));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        auto lines =
            QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts);
        lines.removeIf([](const auto &line) {
            return line.startsWith(u"# ");
        });
        return lines;
    };
    const auto original = read(firstDirectory);
    ASSERT_EQ(original.size(), 1100);
    for (int i = 0; i < original.size(); ++i)
    {
        EXPECT_EQ(original[i], QStringLiteral("fixture_user: %1").arg(i));
    }
    EXPECT_EQ(read(secondDirectory),
              QStringList{
                  QStringLiteral("fixture_user: after the directory change")});
}

TEST(RoomToolsTest, LogRecoveryRestoresDailyAndStreamLogsAfterBlockedDirectory)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto directory = profile.filePath(QStringLiteral("logs"));
    {
        QFile blocker(directory);
        ASSERT_TRUE(blocker.open(QIODevice::WriteOnly));
    }

    LogRecoveryBudget budget;
    LoggingChannel logging(QStringLiteral("fixture"), QStringLiteral("Twitch"),
                           directory, budget);
    LoggingChannel::Row row{};
    row.timestamp = QDateTime::fromString(
        QStringLiteral("2026-12-26T23:59:00Z"), Qt::ISODate);
    row.timestampFormat = QStringLiteral("Disable");
    row.streamID = QStringLiteral("first-stream");
    row.text = QStringLiteral("while blocked");
    logging.addMessage(row);
    logging.flushPending();
    ASSERT_EQ(budget.waiting, 2);

    ASSERT_TRUE(QFile::remove(directory));
    ASSERT_TRUE(QDir().mkpath(directory));
    logging.flushPending(true, true);
    EXPECT_EQ(budget.waiting, 0);
    row.text = QStringLiteral("after repair");
    logging.addMessage(row);
    row.timestamp = row.timestamp.addSecs(120);
    row.streamID = QStringLiteral("next-stream");
    row.text = QStringLiteral("next day and stream");
    logging.addMessage(row);
    logging.flushPending();

    const QDir logs(directory + QStringLiteral("/Twitch/Channels/fixture"));
    const auto read = [&](const QString &suffix) {
        QFile file(logs.filePath(QStringLiteral("fixture-%1.log").arg(suffix)));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        auto lines = file.readAll().split('\n');
        lines.removeIf([](const auto &line) {
            return line.isEmpty() || line.startsWith("# ");
        });
        return lines;
    };
    for (const auto &suffix :
         {QStringLiteral("2026-12-26"), QStringLiteral("first-stream")})
    {
        const QList<QByteArray> expected{"while blocked", "after repair"};
        EXPECT_EQ(read(suffix), expected);
    }
    for (const auto &suffix :
         {QStringLiteral("2026-12-27"), QStringLiteral("next-stream")})
    {
        EXPECT_EQ(read(suffix), QList<QByteArray>{"next day and stream"});
    }
}

TEST(RoomToolsTest, LogRecoveryRetriesWithoutIncomingChatAndKeepsClosedRooms)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto destination = profile.filePath(QStringLiteral("logs"));
    {
        QFile blocker(destination);
        ASSERT_TRUE(blocker.open(QIODevice::WriteOnly));
    }
    RoomProfileApp app(profile.path());
    app.settings.logPath = destination;
    app.settings.enableLogging = true;
    app.settings.logTimestampFormat = QStringLiteral("Disable");
    const auto platform = QStringLiteral("Twitch");
    const auto channel = QStringLiteral("fixture");

    Logging logger(app.settings);
    for (const auto *text : {"first", "second", "third"})
    {
        auto message = std::make_shared<Message>();
        message->messageText = QString::fromLatin1(text);
        logger.addMessage(channel, message, platform, {});
    }
    logger.closeChannel(channel, platform);
    ASSERT_TRUE(logger.recoveryStatus().paused);
    ASSERT_EQ(logger.recoveryStatus().waiting, 3);
    logger.retrySaving();
    logger.sync();
    EXPECT_EQ(logger.recoveryStatus().waiting, 3);

    ASSERT_TRUE(QFile::remove(destination));
    ASSERT_TRUE(QDir().mkpath(destination));
    logger.retrySaving();
    logger.sync();
    EXPECT_FALSE(logger.recoveryStatus().paused);
    EXPECT_EQ(logger.recoveryStatus().waiting, 0);
    EXPECT_EQ(logger.recoveryStatus().skipped, 0);

    QFile file(destination + QStringLiteral("/Twitch/Channels/fixture/fixture-%1.log")
                                 .arg(QDate::currentDate().toString(Qt::ISODate)));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    auto lines = file.readAll().split('\n');
    lines.removeIf([](const auto &line) {
        return line.isEmpty() || line.startsWith("# ");
    });
    const QList<QByteArray> expected{"first", "second", "third"};
    EXPECT_EQ(lines, expected);
}

TEST(RoomToolsTest, LogRecoveryAutomaticallySavesWhenTheFolderReturns)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    const auto destination = profile.filePath(QStringLiteral("logs"));
    {
        QFile blocker(destination);
        ASSERT_TRUE(blocker.open(QIODevice::WriteOnly));
    }
    RoomProfileApp app(profile.path());
    app.settings.logPath = destination;
    app.settings.enableLogging = true;
    Logging logger(app.settings);
    auto message = std::make_shared<Message>();
    message->messageText = QStringLiteral("recover without new chat");
    logger.addMessage(QStringLiteral("fixture"), message,
                      QStringLiteral("Twitch"), {});
    logger.sync();
    ASSERT_TRUE(logger.recoveryStatus().paused);

    ASSERT_TRUE(QFile::remove(destination));
    ASSERT_TRUE(QDir().mkpath(destination));
    QElapsedTimer timeout;
    timeout.start();
    while (logger.recoveryStatus().paused && timeout.elapsed() < 8000)
    {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        QThread::msleep(10);
    }
    EXPECT_EQ(logger.recoveryStatus(), LogRecoveryStatus{});

    QFile file(destination + QStringLiteral("/Twitch/Channels/fixture/fixture-%1.log")
                                 .arg(QDate::currentDate().toString(Qt::ISODate)));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(file.readAll().count("recover without new chat"), 1);
}

TEST(RoomToolsTest, ModerationHistoryKeepsResultsAndOmitsRequestContents)
{
    const QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto time = QDateTime::fromString(
        QStringLiteral("2026-12-26T12:34:56.000Z"), Qt::ISODateWithMs);
    const moderationhistory::Action action{
        .directory = directory.path(),
        .platform = QStringLiteral("Twitch"),
        .roomID = QStringLiteral("27"),
        .room = QStringLiteral("fixture_room"),
        .account = QStringLiteral("fixture_mod"),
        .verb = QStringLiteral("Timeout"),
        .time = time,
    };
    bool successCalled = false;
    QString errorText;
    std::function<void()> success = [&] { successCalled = true; };
    std::function<void(const QString &)> failure = [&](const auto &error) {
        errorText = error;
    };
    moderationhistory::track(action, success, failure);
    success();
    failure(QStringLiteral("private response body"));
    EXPECT_TRUE(successCalled);
    EXPECT_EQ(errorText, QStringLiteral("private response body"));

    QFile file(directory.filePath(QStringLiteral("moderation-history.json")));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const auto bytes = file.readAll();
    const auto rows = QJsonDocument::fromJson(bytes).array();
    ASSERT_EQ(rows.size(), 2);
    EXPECT_FALSE(bytes.contains("private response body"));
    EXPECT_TRUE(rows.at(0).toObject().value("succeeded").toBool());
    const auto row = rows.at(1).toObject();
    EXPECT_FALSE(row.value("succeeded").toBool());
    EXPECT_EQ(row.value("room").toString(), action.room);
    EXPECT_EQ(row.value("account").toString(), action.account);
    EXPECT_EQ(row.value("action").toString(), action.verb);
    EXPECT_EQ(row.value("time").toString(), time.toString(Qt::ISODateWithMs));
}

TEST(RoomToolsTest, LoadsSafeAppearanceAndShortcutByRoom)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    RoomProfileApp app(profile.path());
    QFile file(profile.filePath(QStringLiteral("room-tools.json")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    const auto json = R"({
        "preset:Twitch:one": {
            "role": 1, "textSize": 130, "lineSpacing": 4,
            "quietHighlights": true, "shortcut": "Ctrl+Alt+J"
        },
        "preset:Twitch:two": {
            "role": 2, "textSize": 9999, "stillEmotes": true, "shortcut": "A"
        }
    })";
    ASSERT_GT(file.write(json), 0);
    file.close();

    const auto first = roomPresetFor(QStringLiteral("preset:Twitch:one"));
    EXPECT_EQ(first.role, RoomRole::Viewer);
    EXPECT_EQ(first.appearance.textSize, 130);
    EXPECT_EQ(first.appearance.lineSpacing, 4);
    EXPECT_TRUE(first.quietHighlights);
    EXPECT_FALSE(first.shortcut.isEmpty());

    const auto second = roomPresetFor(QStringLiteral("preset:Twitch:two"));
    EXPECT_EQ(second.role, RoomRole::Vip);
    EXPECT_EQ(second.appearance.textSize, 0);
    EXPECT_EQ(second.appearance.stillEmotes, 1);
    EXPECT_TRUE(second.shortcut.isEmpty());
    EXPECT_EQ(roomPresetFor(QStringLiteral("preset:Twitch:unknown")).role,
              RoomRole::Default);
}

TEST(RoomToolsTest, HandoffShowsSourceAndMessageAsPlainText)
{
    QWidget parent;
    const SavedMessage message{
        .messageId = QStringLiteral("room-message-id"),
        .platform = QStringLiteral("Twitch"),
        .channel = QStringLiteral("fixture"),
        .author = QStringLiteral("viewer"),
        .text = QStringLiteral("<b>actual chat text</b>"),
    };
    showRoomHandoff(&parent, message);

    const auto *dialog = parent.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    for (auto *editor : dialog->findChildren<QPlainTextEdit *>())
    {
        if (editor->isReadOnly())
        {
            EXPECT_TRUE(editor->toPlainText().contains(message.text));
            EXPECT_TRUE(editor->toPlainText().contains(message.messageId));
            EXPECT_TRUE(editor->toPlainText().contains(
                QStringLiteral("https://www.twitch.tv/fixture")));
            return;
        }
    }
    FAIL() << "Missing the original message preview";
}

TEST(RoomToolsTest, MessageStyleEditorPreviewsAndSavesOnlyInItsSplit)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    RoomSplitApp app(profile.path());
    Split split(nullptr);
    Split comparison(nullptr);
    const auto channel = std::make_shared<Channel>(QStringLiteral("fixture"),
                                                   Channel::Type::Twitch);
    split.setChannel(IndirectChannel(channel));
    comparison.setChannel(IndirectChannel(channel));

    const auto sample = std::make_shared<Message>();
    sample->loginName = QStringLiteral("fixture_viewer");
    sample->messageText = QStringLiteral("A first message in this chat");
    sample->flags.set(MessageFlag::FirstMessage);
    showChatMessageStyleEditor(split, sample);
    auto *dialog = split.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    auto *matches = dialog->findChild<QComboBox *>();
    auto *preview = dialog->findChild<QLabel *>(QStringLiteral("messageStylePreview"));
    auto *buttons = dialog->findChild<QDialogButtonBox *>();
    ASSERT_NE(matches, nullptr);
    ASSERT_NE(preview, nullptr);
    ASSERT_NE(buttons, nullptr);
    EXPECT_EQ(matches->currentText(), QStringLiteral("First-time chatters"));
    EXPECT_EQ(preview->text(), sample->messageText);

    const auto originalSize = preview->font().pointSizeF();
    const auto spinBoxes = dialog->findChildren<QSpinBox *>();
    const auto size = std::ranges::find_if(spinBoxes, [](auto *spin) { return spin->maximum() == 160; });
    ASSERT_NE(size, spinBoxes.end());
    (*size)->setValue(140);
    EXPECT_GT(preview->font().pointSizeF(), originalSize);
    for (int width : {430, 340})
    {
        dialog->resize(width, dialog->sizeHint().height());
        dialog->layout()->activate();
        EXPECT_TRUE(dialog->rect().contains(buttons->geometry()));
        EXPECT_TRUE(dialog->rect().contains(preview->geometry()));
    }

    auto *save = buttons->button(QDialogButtonBox::Save);
    ASSERT_NE(save, nullptr);
    save->click();
    const auto &rules = split.getChannelView().messageStyles();
    ASSERT_EQ(rules.size(), 1);
    EXPECT_EQ(rules.front().target.match, ChatStyleMatch::FirstMessage);
    EXPECT_EQ(rules.front().textScale, 140);
    EXPECT_TRUE(comparison.getChannelView().messageStyles().empty());
}

TEST(RoomToolsTest, RoomPresetAndQuickReplyApplyOnlyToTheirRoom)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    RoomSplitApp app(profile.path());
    Split split(nullptr);
    const auto first = std::make_shared<Channel>(QStringLiteral("fixture_one"),
                                                 Channel::Type::Twitch);
    const auto second = std::make_shared<Channel>(QStringLiteral("fixture_two"),
                                                  Channel::Type::Twitch);
    split.setChannel(IndirectChannel(first));
    const auto firstKey = split.roomPresetKey();
    ASSERT_FALSE(firstKey.isEmpty());

    showRoomPreset(&split);
    auto *dialog = split.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    auto *preset = dialog->findChild<QComboBox *>();
    ASSERT_NE(preset, nullptr);
    preset->setCurrentIndex(int(RoomRole::Viewer));
    auto *buttons = dialog->findChild<QDialogButtonBox *>();
    ASSERT_NE(buttons, nullptr);
    buttons->button(QDialogButtonBox::Save)->click();
    EXPECT_EQ(split.effectiveChatAppearance().textSize, 115);
    EXPECT_EQ(roomPresetFor(firstKey).role, RoomRole::Viewer);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    showRoomReplies(&split);
    dialog = split.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    auto *title = dialog->findChild<QLineEdit *>();
    auto *text = dialog->findChild<QPlainTextEdit *>();
    auto *save = namedButton(*dialog, QStringLiteral("Save reply"));
    auto *insert = namedButton(*dialog, QStringLiteral("Insert into draft"));
    ASSERT_NE(title, nullptr);
    ASSERT_NE(text, nullptr);
    ASSERT_NE(save, nullptr);
    ASSERT_NE(insert, nullptr);
    title->setText(QStringLiteral("Rules"));
    text->setPlainText(QStringLiteral("Please check the rules."));
    save->click();

    auto &input = split.getInput();
    input.setInputText(QStringLiteral("Hi."));
    ASSERT_TRUE(insert->isEnabled());
    insert->click();
    EXPECT_EQ(input.getInputText(),
              QStringLiteral("Hi. Please check the rules."));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    split.setChannel(IndirectChannel(second));
    EXPECT_NE(split.roomPresetKey(), firstKey);
    EXPECT_EQ(split.effectiveChatAppearance().textSize, 0);
    EXPECT_TRUE(input.getInputText().isEmpty());
    showRoomReplies(&split);
    dialog = split.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    ASSERT_EQ(dialog->findChild<QComboBox *>()->count(), 1);
    dialog->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    split.setChannel(IndirectChannel(first));
    EXPECT_EQ(split.effectiveChatAppearance().textSize, 115);
    EXPECT_EQ(input.getInputText(),
              QStringLiteral("Hi. Please check the rules."));
}

TEST(RoomToolsTest, ClosingCatchUpAlsoClosesItsCreatorGroupEditor)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    RoomSplitApp app(profile.path());
    QWidget window;
    showGroupCatchUp(&window);

    QPointer catchUp(window.findChild<QDialog *>());
    ASSERT_TRUE(catchUp);
    auto *manage = namedButton(*catchUp, QStringLiteral("Manage groups…"));
    ASSERT_NE(manage, nullptr);
    manage->click();
    QPointer editor(catchUp->findChild<QDialog *>());
    ASSERT_TRUE(editor);
    EXPECT_EQ(editor->windowTitle(), QStringLiteral("Creator Groups"));

    catchUp->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_FALSE(catchUp);
    EXPECT_FALSE(editor);
}

TEST(RoomToolsTest, ChatLookAppliesOnlySelectedValuesToTheChosenSplit)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    RoomSplitApp app(profile.path());
    Split split(nullptr);
    Split second(nullptr);
    const auto channel = std::make_shared<Channel>(
        QStringLiteral("appearance_room"), Channel::Type::Direct);
    split.setChannel(IndirectChannel(channel));
    second.setChannel(IndirectChannel(channel));
    split.setChatAppearance({.lineSpacing = 2});
    const auto code = QStringLiteral(R"({
        "format":"muggyrino-chat-look", "version":1,
        "appearance":{"textSize":130,"lineSpacing":6}
    })");
    showPasteChatLookDialog(split, code);
    auto *dialog = split.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    const auto checkboxes = dialog->findChildren<QCheckBox *>();
    ASSERT_EQ(checkboxes.size(), 2);
    for (auto *checkbox : checkboxes)
    {
        if (checkbox->accessibleName().startsWith(
                QStringLiteral("Line spacing")))
        {
            checkbox->setChecked(false);
        }
    }
    auto *apply = namedButton(*dialog, QStringLiteral("Apply look"));
    ASSERT_NE(apply, nullptr);
    dialog->resize(370, dialog->height());
    QCoreApplication::processEvents();
    EXPECT_LE(dialog->width(), 370);
    EXPECT_TRUE(dialog->rect().contains(
        QRect(apply->mapTo(dialog, QPoint{}), apply->size())));
    apply->click();

    EXPECT_EQ(split.effectiveChatAppearance().textSize, 130);
    EXPECT_EQ(split.effectiveChatAppearance().lineSpacing, 2);
    EXPECT_EQ(second.effectiveChatAppearance().textSize, 0);
    EXPECT_EQ(second.effectiveChatAppearance().lineSpacing, 2);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    showPasteChatLookDialog(split, code);
    dialog = split.findChild<QDialog *>();
    ASSERT_NE(dialog, nullptr);
    apply = namedButton(*dialog, QStringLiteral("Apply look"));
    ASSERT_NE(apply, nullptr);
    const auto other = std::make_shared<Channel>(
        QStringLiteral("new_appearance_room"), Channel::Type::Direct);
    split.setChannel(IndirectChannel(other));
    apply->click();
    EXPECT_TRUE(dialog->isVisible());
    EXPECT_EQ(split.effectiveChatAppearance(), ChatAppearance{});
}

TEST(RoomToolsTest, FilteredSavedMessagesUsesTheExactTwitchAuthor)
{
    const QTemporaryDir profile;
    ASSERT_TRUE(profile.isValid());
    RoomProfileApp app(profile.path());
    const auto save = [&](QString platform, QString author, QString text,
                          QString messageId) {
        return saveChatMessage(profile.path(),
                               {.messageId = std::move(messageId),
                                .platform = std::move(platform),
                                .channel = QStringLiteral("fixture"),
                                .author = std::move(author),
                                .text = std::move(text)});
    };
    ASSERT_TRUE(save(QStringLiteral("Twitch"), QStringLiteral("SAMPLE_USER"),
                     QStringLiteral("Exact account match"), QStringLiteral("1")));
    ASSERT_TRUE(save(QStringLiteral("Twitch"), QStringLiteral("sample_user_2"),
                     QStringLiteral("Mentions sample_user"), QStringLiteral("2")));
    ASSERT_TRUE(save(QStringLiteral("Kick"), QStringLiteral("sample_user"),
                     QStringLiteral("Same name on another platform"),
                     QStringLiteral("3")));

    QWidget owner;
    const auto findDialog = [&] -> SavedMessagesDialog * {
        for (auto *child : owner.children())
        {
            if (auto *dialog = dynamic_cast<SavedMessagesDialog *>(child))
            {
                return dialog;
            }
        }
        return nullptr;
    };
    SavedMessagesDialog::showForTwitchAuthor(
        &owner, QStringLiteral("sample_user\n"));
    EXPECT_EQ(findDialog(), nullptr);

    SavedMessagesDialog::showForTwitchAuthor(&owner, QStringLiteral("sample_user"));
    auto *dialog = findDialog();
    ASSERT_NE(dialog, nullptr);
    auto *list = dialog->findChild<QListWidget *>();
    ASSERT_NE(list, nullptr);
    ASSERT_EQ(list->count(), 1);
    EXPECT_TRUE(list->item(0)->text().contains(QStringLiteral("Exact account match")));

    app.profileStreamerMode.setEnabled(true);
    EXPECT_FALSE(dialog->isVisible());
    SavedMessagesDialog::showForTwitchAuthor(&owner, QStringLiteral("sample_user"));
    EXPECT_FALSE(dialog->isVisible());

    app.profileStreamerMode.setEnabled(false);
    SavedMessagesDialog::showForTwitchAuthor(&owner, QStringLiteral("sample_user"));
    EXPECT_EQ(findDialog(), dialog);
    EXPECT_TRUE(dialog->isVisible());
}
