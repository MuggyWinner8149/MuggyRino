// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/AskMuggyActions.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "controllers/filters/FilterRecord.hpp"
#include "messages/layouts/MessageLayout.hpp"
#include "messages/Message.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/splits/SplitInput.hpp"
#include "widgets/Window.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace chatterino::askmuggy {
namespace {

using namespace Qt::StringLiterals;

constexpr int MAX_ROWS = 60;
constexpr int MAX_INSPECTED_PER_SPLIT = 220;

bool containsLink(const QString &text)
{
    return text.contains(u"http://", Qt::CaseInsensitive) ||
           text.contains(u"https://", Qt::CaseInsensitive);
}

QString literal(const QString &term)
{
    // JSON escapes quote and backslash exactly once for a filter string token.
    const auto array =
        QJsonDocument(QJsonArray{term}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

QString expressionFor(const Action &action)
{
    const auto term = action.fields.value("term"_L1).toString();
    const auto condition =
        action.fields.value("match"_L1).toString() == u"links"
            ? u"(message.content contains \"http://\" || message.content contains \"https://\")"_s
            : u"(message.content contains %1)"_s.arg(literal(term));
    return action.fields.value("mode"_L1).toString() == u"hide"
               ? u"!%1"_s.arg(condition)
               : condition;
}

ChatAppearance changedAppearance(ChatAppearance current,
                                 const QJsonObject &fields)
{
    constexpr std::array mapping{
        std::pair{"textSize"_L1, &ChatAppearance::textSize},
        std::pair{"timestampSize"_L1, &ChatAppearance::timestampSize},
        std::pair{"badgeSize"_L1, &ChatAppearance::badgeSize},
        std::pair{"lineSpacing"_L1, &ChatAppearance::lineSpacing},
        std::pair{"iconSize"_L1, &ChatAppearance::iconSize},
        std::pair{"backgroundDimming"_L1, &ChatAppearance::backgroundDimming},
        std::pair{"stillEmotes"_L1, &ChatAppearance::stillEmotes},
    };
    for (const auto &[key, field] : mapping)
    {
        if (fields.contains(key))
        {
            current.*field = fields.value(key).toInt();
        }
    }
    return current.normalized();
}

void appendRows(QList<ChatRow> &rows, Split *split, bool sinceBookmark,
                int quota)
{
    if (!split || quota <= 0 || rows.size() >= MAX_ROWS)
    {
        return;
    }
    auto &view = split->getChannelView();
    const auto bookmark =
        sinceBookmark ? split->readingPosition() : std::nullopt;
    if (sinceBookmark && !bookmark)
    {
        return;
    }
    const auto &messages = view.getMessagesSnapshot();
    int inspected = 0;
    int added = 0;
    for (auto it = messages.rbegin();
         it != messages.rend() && inspected < MAX_INSPECTED_PER_SPLIT &&
         added < quota && rows.size() < MAX_ROWS;
         ++it, ++inspected)
    {
        const auto *message = (*it)->getMessage();
        if (!message)
        {
            continue;
        }
        if (message->flags.has(MessageFlag::SharedMessage))
        {
            continue;
        }
        auto row = view.publicMessageForTools(*message);
        if (!row || (bookmark && (!row->sentAt.isValid() ||
                                  row->sentAt <= bookmark->timestamp)))
        {
            continue;
        }
        row->text = row->text.simplified().left(420);
        row->author = row->author.left(70);
        row->channel = row->channel.left(80);
        if (row->text.isEmpty())
        {
            continue;
        }
        rows.append({split, std::move(*row),
                     message->flags.has(MessageFlag::FirstMessage),
                     message->flags.has(MessageFlag::Highlighted)});
        ++added;
    }
}

bool writeNewFile(const QString &path, const QByteArray &contents)
{
    const QFileInfo target(path);
    if (target.exists() || target.isSymLink())
    {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
    {
        return false;
    }
    if (!file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(contents) != contents.size() || !file.flush())
    {
        file.close();
        QFile::remove(path);
        return false;
    }
    return true;
}

void prepareWorkshop(QDialog *dialog, QLabel *status, QPushButton *prepare,
                     QPushButton *reveal, const QString &title,
                     const QString &brief)
{
    const auto git = QStandardPaths::findExecutable(u"git"_s);
    if (git.isEmpty())
    {
        status->setText(u"Install Git to prepare a separate checkout."_s);
        return;
    }
    const auto source = QFileDialog::getExistingDirectory(
        dialog, u"Select a trusted MuggyRino source checkout"_s);
    if (source.isEmpty())
    {
        return;
    }
    const auto root = QFileInfo(source).canonicalFilePath();
    const QDir repo(root);
    if (root.isEmpty() || !repo.exists(u".git"_s) ||
        !repo.exists(u"README-MuggyRino.md"_s))
    {
        status->setText(u"Select the root of a MuggyRino Git checkout."_s);
        return;
    }
    const auto folder = QFileDialog::getExistingDirectory(
        dialog, u"Choose a folder for the separate checkout"_s);
    if (folder.isEmpty())
    {
        return;
    }
    const auto canonical = QFileInfo(folder).canonicalFilePath();
    if (canonical.isEmpty() ||
        canonical.compare(root, Qt::CaseInsensitive) == 0 ||
        canonical.startsWith(root + u'/', Qt::CaseInsensitive))
    {
        status->setText(
            u"Choose a destination outside the existing checkout."_s);
        return;
    }
    const auto destination = QDir(canonical).filePath(
        u"muggy-workshop-"_s +
        QUuid::createUuid().toString(QUuid::Id128).left(12));
    if (QMessageBox::question(
            dialog, u"Create workshop checkout"_s,
            u"Create a detached Git worktree from the current commit in %1?\n\nNew folder\n%2"_s
                .arg(root, destination)) != QMessageBox::Yes)
    {
        return;
    }

    auto *process = new QProcess(QCoreApplication::instance());
    auto environment = QProcessEnvironment::systemEnvironment();
    const auto keys = environment.keys();
    for (const auto &key : keys)
    {
        // Accept only the repository and commit selected by the user.
        if (key.startsWith(u"GIT_"))
        {
            environment.remove(key);
        }
    }
    environment.insert(u"GIT_CONFIG_NOSYSTEM"_s, u"1"_s);
    environment.insert(u"GIT_CONFIG_GLOBAL"_s, QProcess::nullDevice());
    environment.insert(u"GIT_ATTR_NOSYSTEM"_s, u"1"_s);
    environment.insert(u"GIT_TERMINAL_PROMPT"_s, u"0"_s);
    process->setProcessEnvironment(environment);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    prepare->setEnabled(false);
    status->setText(u"Creating the separate checkout…"_s);

    const auto briefFile = QDir(destination).filePath(u"ASK-MUGGY-BRIEF.md"_s);
    const auto bytes =
        u"# %1\n\n%2\n\nReview changes and run the project checks before publishing.\n"_s
            .arg(title, brief)
            .toUtf8();
    QObject::connect(
        process, &QProcess::finished, process,
        [process, status = QPointer(status), prepare = QPointer(prepare),
         reveal = QPointer(reveal), destination, briefFile,
         bytes](int exit, QProcess::ExitStatus result) {
            process->deleteLater();
            const bool ready =
                result == QProcess::NormalExit && exit == 0 &&
                QFileInfo(destination).canonicalFilePath() == destination;
            const bool written = ready && writeNewFile(briefFile, bytes);
            if (status && prepare && reveal)
            {
                status->setText(
                    !ready
                        ? u"Git could not finish creating the checkout. Check the selected repository, space, and access."_s
                    : written
                        ? u"Checkout and coding brief are ready."_s
                        : u"The checkout is ready. Save the brief separately from this dialog."_s);
                prepare->setEnabled(true);
                if (ready)
                {
                    reveal->setProperty("askMuggyCheckout", destination);
                    reveal->setEnabled(true);
                }
            }
        });
    QObject::connect(
        process, &QProcess::errorOccurred, process,
        [process, status = QPointer(status),
         prepare = QPointer(prepare)](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
            {
                if (status && prepare)
                {
                    status->setText(u"Git could not start."_s);
                    prepare->setEnabled(true);
                }
                process->deleteLater();
            }
        });
    QTimer::singleShot(90000, process, [process] {
        if (process->state() != QProcess::NotRunning)
        {
            process->kill();
        }
    });
    process->start(git, {u"-C"_s, root, u"-c"_s,
                         u"core.hooksPath="_s + QProcess::nullDevice(), u"-c"_s,
                         u"submodule.recurse=false"_s, u"worktree"_s, u"add"_s,
                         u"--detach"_s, destination, u"HEAD"_s});
}

QDialog *showDraft(QWidget *parent, const Action &action)
{
    const bool plugin = action.kind == ActionKind::PluginDraft;
    const auto title = action.fields.value("title"_L1).toString().trimmed();
    const auto content =
        action.fields.value(plugin ? "lua"_L1 : "brief"_L1).toString();
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(plugin ? u"Lua draft · %1"_s.arg(title)
                                  : u"Coding brief · %1"_s.arg(title));
    auto *layout = new QVBoxLayout(dialog);
    auto *help = new QLabel(
        plugin
            ? u"Review this Lua code before installing it through Settings → Plugins. The draft is a text file with an empty permission list."_s
            : u"Give this brief to your coding tool in a separate MuggyRino checkout. It includes your requested change and acceptance checks."_s,
        dialog);
    help->setWordWrap(true);
    help->setTextFormat(Qt::PlainText);
    layout->addWidget(help);
    auto *preview = new QPlainTextEdit(content, dialog);
    preview->setReadOnly(true);
    preview->setAccessibleName(plugin ? u"Lua draft code"_s
                                      : u"Coding brief"_s);
    layout->addWidget(preview);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *save =
        buttons->addButton(plugin ? u"Export Lua draft…"_s : u"Save brief…"_s,
                           QDialogButtonBox::ActionRole);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::close);
    QObject::connect(
        save, &QPushButton::clicked, dialog,
        [dialog, status, title, content, plugin] {
            if (!plugin)
            {
                const auto file = QFileDialog::getSaveFileName(
                    dialog, u"Save coding brief"_s, u"muggyrino-brief.md"_s,
                    u"Markdown (*.md)"_s, nullptr,
                    QFileDialog::DontConfirmOverwrite);
                if (!file.isEmpty())
                {
                    const auto bytes =
                        (u"# %1\n\n%2\n\nOpen a separate MuggyRino checkout, test the changes, and review the diff before release.\n"_s
                             .arg(title, content))
                            .toUtf8();
                    status->setText(
                        writeNewFile(file, bytes)
                            ? u"Saved coding brief."_s
                            : u"Could not save there. Choose a new file name."_s);
                }
                return;
            }
            const auto folder = QFileDialog::getExistingDirectory(
                dialog, u"Choose where to export the draft"_s);
            if (folder.isEmpty())
            {
                return;
            }
            // Export a draft to its own directory. Never put code in the live plugin tree.
            const QFileInfo selected(folder);
            const auto plugins =
                QFileInfo(getApp()->getPaths().pluginsDirectory)
                    .canonicalFilePath();
            const auto canonical = selected.canonicalFilePath();
            if (canonical.isEmpty() || selected.isSymLink() ||
                (!plugins.isEmpty() &&
                 (canonical == plugins ||
                  canonical.startsWith(plugins + u'/', Qt::CaseInsensitive))))
            {
                status->setText(
                    u"Choose a folder outside MuggyRino’s live Plugins directory."_s);
                return;
            }
            QDir root(canonical);
            const auto subfolder =
                u"muggy-lua-draft-"_s +
                QUuid::createUuid().toString(QUuid::Id128).left(12);
            if (!root.mkdir(subfolder))
            {
                status->setText(u"Could not create a draft folder."_s);
                return;
            }
            QDir draft(root.filePath(subfolder));
            const auto lua = draft.filePath(u"init.lua"_s);
            const auto info = draft.filePath(u"info.json"_s);
            const auto metadata =
                QJsonDocument(
                    QJsonObject{{"name"_L1, title},
                                {"version"_L1, "1.0.0"_L1},
                                {"description"_L1,
                                 "Ask Muggy draft. Review before installing."},
                                {"authors"_L1, QJsonArray{"Local user"_L1}},
                                {"permissions"_L1, QJsonArray{}}})
                    .toJson(QJsonDocument::Indented);
            if (!writeNewFile(lua, content.toUtf8()) ||
                !writeNewFile(info, metadata))
            {
                QFile::remove(lua);
                QFile::remove(info);
                root.rmdir(subfolder);
                status->setText(u"Could not export both draft files."_s);
                return;
            }
            status->setText(u"Exported draft to %1"_s.arg(
                QDir::toNativeSeparators(draft.absolutePath())));
        });
    layout->addWidget(buttons);
    if (!plugin)
    {
        auto *workshop = new QDialogButtonBox(dialog);
        auto *prepare = workshop->addButton(u"Create separate checkout…"_s,
                                            QDialogButtonBox::ActionRole);
        auto *reveal = workshop->addButton(u"Open checkout folder"_s,
                                           QDialogButtonBox::ActionRole);
        reveal->setEnabled(false);
        QObject::connect(prepare, &QPushButton::clicked, dialog,
                         [dialog, status, prepare, reveal, title, content] {
                             prepareWorkshop(dialog, status, prepare, reveal,
                                             title, content);
                         });
        QObject::connect(reveal, &QPushButton::clicked, dialog, [reveal] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(
                reveal->property("askMuggyCheckout").toString()));
        });
        layout->addWidget(workshop);
    }
    dialog->resize(540, 390);
    dialog->show();
    return dialog;
}

QString columnLabel(const QString &key)
{
    if (key == u"questions")
        return u"Questions"_s;
    if (key == u"mentions")
        return u"Highlighted messages"_s;
    if (key == u"links")
        return u"Links"_s;
    if (key == u"repeat_links")
        return u"Repeated links"_s;
    return u"First messages"_s;
}

QStringList linksIn(const QString &text)
{
    static const QRegularExpression pattern(
        uR"(https?://[^\s<>"']+)"_s, QRegularExpression::CaseInsensitiveOption);
    QStringList links;
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext() && links.size() < 8)
    {
        const auto url = QUrl(matches.next().captured(), QUrl::StrictMode);
        if (url.isValid() && !url.host().isEmpty())
        {
            links.append(url.adjusted(QUrl::RemoveFragment)
                             .toString(QUrl::FullyEncoded));
        }
    }
    links.removeDuplicates();
    return links;
}

bool belongsToColumn(const ChatRow &row, const QString &column,
                     const QHash<QString, int> &repeats)
{
    if (column == u"questions")
        return row.message.text.contains(u'?');
    if (column == u"mentions")
        return row.mention;
    if (column == u"links")
        return containsLink(row.message.text);
    if (column == u"repeat_links")
    {
        return std::ranges::any_of(linksIn(row.message.text),
                                   [&repeats](const QString &link) {
                                       return repeats.value(link) > 1;
                                   });
    }
    return row.first;
}

QDialog *showDashboard(QWidget *parent, Window *window, Split *split,
                       const Action &action)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const auto title = action.fields.value("title"_L1).toString();
    dialog->setWindowTitle(title);
    auto *layout = new QVBoxLayout(dialog);
    auto *caption = new QLabel(
        u"Dashboard for the selected split · double-click a row to jump to chat."_s,
        dialog);
    caption->setWordWrap(true);
    caption->setTextFormat(Qt::PlainText);
    layout->addWidget(caption);
    auto *allChats =
        new QCheckBox(u"Include public chats from this window"_s, dialog);
    layout->addWidget(allChats);
    auto *list = new QListWidget(dialog);
    list->setWordWrap(true);
    layout->addWidget(list);
    auto displayed = std::make_shared<QList<ChatRow>>();
    const auto refresh = [list, caption, displayed, allChats, action,
                          window = QPointer(window), split = QPointer(split)] {
        list->clear();
        displayed->clear();
        const auto channel = roomId(split);
        caption->setText(
            channel.isEmpty()
                ? u"The selected split is closed."_s
                : u"%1 · double-click a row to jump to chat."_s.arg(channel));
        const auto rows =
            chatRows(window, split,
                     allChats->isChecked() ? ChatScope::OpenSplits
                                           : ChatScope::CurrentSplit);
        QHash<QString, int> repeated;
        if (action.fields.value("columns"_L1)
                .toArray()
                .contains("repeat_links"_L1))
        {
            for (const auto &row : rows)
            {
                for (const auto &link : linksIn(row.message.text))
                {
                    ++repeated[link];
                }
            }
        }
        for (const auto &value : action.fields.value("columns"_L1).toArray())
        {
            const auto column = value.toString();
            for (const auto &row : rows)
            {
                if (!belongsToColumn(row, column, repeated))
                {
                    continue;
                }
                auto *item = new QListWidgetItem(
                    u"%1 · %2 · %3"_s.arg(columnLabel(column),
                                          row.message.channel,
                                          row.message.text),
                    list);
                item->setData(Qt::UserRole, displayed->size());
                displayed->append(row);
            }
        }
        if (displayed->isEmpty())
        {
            auto *item = new QListWidgetItem(
                u"No matches in the recent public messages."_s, list);
            item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
        }
    };
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *refreshButton =
        buttons->addButton(u"Refresh"_s, QDialogButtonBox::ActionRole);
    auto *exportButton =
        buttons->addButton(u"Export overlay…"_s, QDialogButtonBox::ActionRole);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::close);
    QObject::connect(refreshButton, &QPushButton::clicked, dialog, refresh);
    QObject::connect(allChats, &QCheckBox::toggled, dialog, refresh);
    QObject::connect(list, &QListWidget::itemDoubleClicked, dialog,
                     [displayed](QListWidgetItem *item) {
                         const auto index = item->data(Qt::UserRole).toInt();
                         if (item->data(Qt::UserRole).isValid() && index >= 0 &&
                             index < displayed->size())
                         {
                             jumpToRow(displayed->at(index));
                         }
                     });
    QObject::connect(
        exportButton, &QPushButton::clicked, dialog,
        [dialog, caption, displayed, title] {
            if (displayed->isEmpty())
            {
                caption->setText(
                    u"Refresh the dashboard with public messages before exporting."_s);
                return;
            }
            const auto file = QFileDialog::getSaveFileName(
                dialog, u"Export visible messages for an OBS browser source"_s,
                u"muggyrino-overlay.html"_s, u"HTML (*.html)"_s, nullptr,
                QFileDialog::DontConfirmOverwrite);
            if (file.isEmpty())
            {
                return;
            }
            QString html =
                uR"(<!doctype html><meta charset="utf-8"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'"><style>body{background:transparent;color:white;font:18px system-ui}main{background:#15181de8;padding:16px;border-radius:10px}p{overflow-wrap:anywhere}</style><main>)"_s;
            html += u"<h1>%1</h1>"_s.arg(title.toHtmlEscaped());
            for (const auto &row : std::as_const(*displayed))
            {
                html += u"<p>%1</p>"_s.arg(row.message.text.toHtmlEscaped());
            }
            html += u"</main>"_s;
            caption->setText(
                writeNewFile(file, html.toUtf8())
                    ? u"Saved a static overlay of the displayed messages."_s
                    : u"Could not write a new overlay file at that location."_s);
        });
    layout->addWidget(buttons);
    dialog->resize(540, 370);
    refresh();
    dialog->show();
    return dialog;
}

}  // namespace

QList<ChatRow> chatRows(Window *window, Split *split, ChatScope scope)
{
    QList<ChatRow> rows;
    if (scope != ChatScope::OpenSplits || !window)
    {
        appendRows(rows, split, scope == ChatScope::SinceBookmark, MAX_ROWS);
    }
    else
    {
        appendRows(rows, split, false, 18);
        QSet<QString> rooms{roomId(split)};
        window->getNotebook().forEachSplit([&](Split *other) {
            if (rows.size() >= MAX_ROWS)
            {
                return;
            }
            const auto room = roomId(other);
            if (!room.isEmpty() && !rooms.contains(room))
            {
                rooms.insert(room);
                appendRows(rows, other, false, 14);
            }
        });
    }

    std::ranges::stable_sort(rows, {}, [](const ChatRow &row) {
        return row.message.sentAt;
    });
    return rows;
}

QJsonArray publicContext(const QList<ChatRow> &rows)
{
    QJsonArray result;
    for (qsizetype i = 0; i < rows.size(); ++i)
    {
        const auto &message = rows.at(i).message;
        result.append(
            QJsonObject{{"row"_L1, int(i + 1)},
                        {"room"_L1, message.platform + u'/' + message.channel},
                        {"time"_L1, message.sentAt.toString(Qt::ISODate)},
                        {"text"_L1, message.text}});
    }
    return sanitizeChatContext(result);
}

bool jumpToRow(const ChatRow &row)
{
    if (!row.split || row.message.messageId.isEmpty() ||
        !row.split->getChannelView().scrollToMessageId(row.message.messageId))
    {
        return false;
    }
    getApp()->getWindows()->select(row.split);
    return true;
}

int filterMatches(const Action &action, const QList<ChatRow> &rows)
{
    const auto term = action.fields.value("term"_L1).toString();
    const bool links = action.fields.value("match"_L1).toString() == u"links";
    return int(std::ranges::count_if(rows, [&](const ChatRow &row) {
        return links ? containsLink(row.message.text)
                     : row.message.text.contains(term, Qt::CaseInsensitive);
    }));
}

QJsonObject workspaceLayout(const Action &action)
{
    QJsonArray tabs;
    for (const auto &value : action.fields.value("channels"_L1).toArray())
    {
        const auto channel = value.toString();
        const auto colon = channel.indexOf(u':');
        const auto platform = channel.left(colon);
        const auto name = channel.mid(colon + 1);
        tabs.append(QJsonObject{
            {"title"_L1, name},
            {"selected"_L1, tabs.isEmpty()},
            {"splits2"_L1,
             QJsonObject{{"type"_L1, "split"_L1},
                         {"data"_L1, QJsonObject{{"type"_L1, platform},
                                                 {"name"_L1, name},
                                                 {"anonymous"_L1,
                                                  platform == u"twitch"}}}}}});
    }
    return {{"tabs"_L1, tabs}, {"groups"_L1, QJsonArray{}}};
}

bool needsSplit(ActionKind kind)
{
    return kind == ActionKind::Appearance || kind == ActionKind::Filter ||
           kind == ActionKind::Dashboard || kind == ActionKind::DraftReply;
}

QString roomId(Split *split)
{
    if (!split || !split->getChannel() || split->getChannel()->isEmpty())
    {
        return {};
    }
    const auto channel = split->getChannel();
    QString platform;
    switch (channel->getType())
    {
        case Channel::Type::Twitch:
            platform = u"Twitch"_s;
            break;
        case Channel::Type::Kick:
            platform = u"Kick"_s;
            break;
        case Channel::Type::YouTube:
            platform = u"YouTube"_s;
            break;
        case Channel::Type::TikTok:
            platform = u"TikTok"_s;
            break;
        default:
            platform = u"Chat"_s;
            break;
    }
    return u"%1 · %2"_s.arg(platform, channel->getName());
}

ExpectedStr<Applied> apply(Window *window, Split *split, QWidget *parent,
                           const Plan &plan)
{
    // Validate again at the execution boundary, including plans from recipes.
    auto checked = decodePlan(encodePlan(plan));
    if (!checked || !window || checked->actions.isEmpty())
    {
        return makeUnexpected(
            checked ? u"Open a chat window and choose a plan with changes."_s
                    : checked.error());
    }

    Applied outcome;
    outcome.split = split;
    outcome.room = roomId(split);
    std::shared_ptr<FilterRecord> filter;
    QJsonObject sceneLayout;
    for (const auto &action : checked->actions)
    {
        if (needsSplit(action.kind) && outcome.room.isEmpty())
        {
            return makeUnexpected(
                u"Open a chat split before applying this plan."_s);
        }
        if (action.kind == ActionKind::Appearance)
        {
            outcome.appearanceBefore =
                split->appearanceAtScope(ChatAppearanceScope::Split);
            outcome.appearanceAfter =
                changedAppearance(*outcome.appearanceBefore, action.fields);
        }
        if (action.kind == ActionKind::Filter)
        {
            auto *settings = getSettings();
            if (!settings->isSaveEnabled() ||
                settings->filterRecords.readOnly()->size() >= 500)
            {
                return makeUnexpected(
                    u"This profile cannot save another filter."_s);
            }
            filter = std::make_shared<FilterRecord>(
                u"Ask Muggy · %1"_s.arg(
                    action.fields.value("match"_L1).toString() == u"links"
                        ? u"Links"_s
                        : action.fields.value("term"_L1).toString().left(40)),
                expressionFor(action));
            if (!filter->valid())
            {
                return makeUnexpected(
                    u"The filter could not be compiled. No changes were applied."_s);
            }
            outcome.addedFilter = filter->getId();
            outcome.addedFilterExpression = filter->getFilter();
            outcome.addedFilterName = filter->getName();
            outcome.filtersBefore = split->getFilters();
            outcome.filtersAfter = outcome.filtersBefore;
            outcome.filtersAfter.append(outcome.addedFilter);
        }
        if (action.kind == ActionKind::DraftReply)
        {
            if (!split->getInput().getInputText().isEmpty())
            {
                return makeUnexpected(
                    u"This split already has a draft. Finish or clear it before applying another."_s);
            }
            outcome.draft = action.fields.value("text"_L1).toString();
        }
        if (action.kind == ActionKind::Workspace)
        {
            sceneLayout = workspaceLayout(action);
            if (!validateWorkspaceSceneLayout(sceneLayout))
            {
                return makeUnexpected(
                    u"The workspace would not fit in MuggyRino’s layout limits."_s);
            }
        }
    }

    if (filter)
    {
        auto *settings = getSettings();
        auto &records = settings->filterRecords;
        records.append(filter);
        settings->syncFilterRecords();
        using SaveResult = pajlada::Settings::SettingManager::SaveResult;
        if (settings->requestSave() != SaveResult::Success)
        {
            records.removeFirstMatching([&](const auto &entry) {
                return entry == filter;
            });
            settings->syncFilterRecords();
            return makeUnexpected(
                u"Could not save the filter. No changes were applied."_s);
        }
        split->setFilters(outcome.filtersAfter);
    }

    if (outcome.appearanceAfter)
    {
        split->setAppearanceAtScope(ChatAppearanceScope::Split,
                                    *outcome.appearanceAfter);
    }
    if (!outcome.draft.isEmpty())
    {
        split->getInput().setInputText(outcome.draft);
    }
    if (!sceneLayout.isEmpty())
    {
        outcome.scene = openWorkspaceLayout(window, sceneLayout);
        outcome.sceneFingerprint = workspaceLayoutFingerprint(outcome.scene);
    }
    for (const auto &action : checked->actions)
    {
        if (action.kind == ActionKind::Dashboard)
        {
            outcome.dialogs.append(
                showDashboard(parent, window, split, action));
        }
        else if (action.kind == ActionKind::PluginDraft ||
                 action.kind == ActionKind::Workshop)
        {
            outcome.dialogs.append(showDraft(parent, action));
        }
    }
    getApp()->getWindows()->queueSave();
    return outcome;
}

ExpectedStr<void> undo(const Applied &applied)
{
    if (applied.appearanceAfter || !applied.addedFilter.isNull() ||
        !applied.draft.isEmpty())
    {
        if (!applied.split || roomId(applied.split) != applied.room ||
            (applied.appearanceAfter &&
             applied.split->appearanceAtScope(ChatAppearanceScope::Split) !=
                 *applied.appearanceAfter) ||
            (!applied.addedFilter.isNull() &&
             applied.split->getFilters() != applied.filtersAfter))
        {
            return makeUnexpected(
                u"This split changed after applying the plan. Its newer settings were kept."_s);
        }
    }
    if (!applied.draft.isEmpty() &&
        applied.split->getInput().getInputText() != applied.draft)
    {
        return makeUnexpected(
            u"The draft already changed. The current composer was kept."_s);
    }
    if (applied.scene &&
        !canCloseWorkspaceLayout(applied.scene, applied.sceneFingerprint))
    {
        return makeUnexpected(
            u"The workspace has edits or active work. It was kept open."_s);
    }
    if (!applied.addedFilter.isNull())
    {
        auto *settings = getSettings();
        auto &records = settings->filterRecords;
        const auto snapshot = records.readOnly();
        const auto found =
            std::ranges::find_if(*snapshot, [&](const auto &entry) {
                return entry->getId() == applied.addedFilter;
            });
        if (found == snapshot->end() ||
            (*found)->getFilter() != applied.addedFilterExpression ||
            (*found)->getName() != applied.addedFilterName)
        {
            return makeUnexpected(
                u"The created filter was already changed in Settings."_s);
        }

        // A filter may have been reused after creation. Keep those other splits intact.
        bool reused = false;
        for (auto *window : getApp()->getWindows()->windows())
        {
            window->getNotebook().forEachSplit([&](Split *split) {
                reused = reused ||
                         (split != applied.split &&
                          split->getFilters().contains(applied.addedFilter));
            });
        }
        if (reused)
        {
            return makeUnexpected(
                u"Another split is now using this filter. Its settings were kept."_s);
        }
        const auto record = *found;
        records.removeFirstMatching([&](const auto &entry) {
            return entry == record;
        });
        settings->syncFilterRecords();
        using SaveResult = pajlada::Settings::SettingManager::SaveResult;
        if (settings->requestSave() != SaveResult::Success)
        {
            records.append(record);
            settings->syncFilterRecords();
            return makeUnexpected(
                u"Could not save the undo. The current filter was kept."_s);
        }
        applied.split->setFilters(applied.filtersBefore);
    }
    if (applied.appearanceBefore)
    {
        applied.split->setAppearanceAtScope(ChatAppearanceScope::Split,
                                            *applied.appearanceBefore, false);
    }
    if (!applied.draft.isEmpty())
    {
        applied.split->getInput().setInputText({});
    }
    for (const auto &dialog : applied.dialogs)
    {
        if (dialog)
        {
            dialog->close();
        }
    }
    if (applied.scene)
    {
        applied.scene->close();
    }
    getApp()->getWindows()->queueSave();
    return {};
}

}  // namespace chatterino::askmuggy
