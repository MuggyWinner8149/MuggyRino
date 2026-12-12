// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#include "util/CustomMessageActions.hpp"

#include "singletons/Theme.hpp"
#include "util/Clipboard.hpp"
#include "util/SavedMessages.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QToolTip>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace chatterino {
namespace {

using namespace Qt::Literals::StringLiterals;

constexpr qsizetype MAX_ACTIONS = 24;
constexpr qsizetype MAX_FILE_BYTES = 512 * 1024;
constexpr qsizetype MAX_LABEL_LENGTH = 80;
constexpr qsizetype MAX_CHANNEL_LENGTH = 512;
constexpr qsizetype MAX_TEMPLATE_LENGTH = 2048;
constexpr qsizetype MAX_NOTE_LENGTH = 1024;
constexpr qsizetype MAX_COPY_LENGTH = 64 * 1024;
const auto PLATFORMS =
    std::array{u"Twitch"_s, u"Kick"_s, u"YouTube"_s, u"TikTok"_s};

struct Action {
    QString id;
    QString name;
    QString format;
    QString platform;
    QString channel;
    bool saveNote = false;
    bool enabled = true;

    bool operator==(const Action &) const = default;
};

using Actions = std::vector<Action>;

QString actionsPath(const QString &directory)
{
    if (directory.isEmpty() || !QDir(directory).exists())
    {
        return {};
    }
    return QDir(directory).filePath(u"custom-message-actions.json"_s);
}

QString validate(const Action &action)
{
    if (action.name.trimmed().isEmpty() ||
        action.name.size() > MAX_LABEL_LENGTH ||
        std::ranges::any_of(action.name, [](QChar letter) {
            return letter.category() == QChar::Other_Control;
        }))
    {
        return u"Enter an action name of up to 80 characters."_s;
    }
    if (action.format.trimmed().isEmpty() ||
        action.format.size() > MAX_TEMPLATE_LENGTH)
    {
        return u"Enter a template of up to 2,048 characters."_s;
    }
    if ((!action.platform.isEmpty() &&
         std::ranges::find(PLATFORMS, action.platform) == PLATFORMS.end()) ||
        action.channel.size() > MAX_CHANNEL_LENGTH)
    {
        return u"The action’s platform or channel is invalid."_s;
    }
    return {};
}

ExpectedStr<Actions> loadActions(const QString &path)
{
    if (path.isEmpty())
    {
        return makeUnexpected(u"The MuggyRino profile is unavailable."_s);
    }
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
    {
        return makeUnexpected(
            u"Message actions require a regular profile file."_s);
    }
    if (!info.exists())
    {
        return Actions{};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MAX_FILE_BYTES)
    {
        return makeUnexpected(u"Could not read message actions."_s);
    }
    const auto bytes = file.read(MAX_FILE_BYTES + 1);
    if (file.error() != QFileDevice::NoError || !file.atEnd() ||
        bytes.size() > MAX_FILE_BYTES)
    {
        return makeUnexpected(u"Could not read message actions."_s);
    }
    const auto document = QJsonDocument::fromJson(bytes);
    const auto root = document.object();
    const auto actions = root.value("actions"_L1);
    if (!document.isObject() || root.value("version"_L1).toInt() != 1 ||
        !actions.isArray() || actions.toArray().size() > MAX_ACTIONS)
    {
        return makeUnexpected(
            u"The message actions file has an unsupported format."_s);
    }

    Actions result;
    for (const auto &value : actions.toArray())
    {
        const auto object = value.toObject();
        const auto id = object.value("id"_L1);
        const auto name = object.value("name"_L1);
        const auto format = object.value("format"_L1);
        const auto platform = object.value("platform"_L1);
        const auto channel = object.value("channel"_L1);
        const auto saveNote = object.value("saveNote"_L1);
        const auto enabled = object.value("enabled"_L1);
        if (!value.isObject() || !id.isString() || !name.isString() ||
            !format.isString() || !platform.isString() || !channel.isString() ||
            !saveNote.isBool() || !enabled.isBool())
        {
            return makeUnexpected(
                u"The message actions file contains an invalid entry."_s);
        }
        Action entry{
            .id = id.toString(),
            .name = name.toString(),
            .format = format.toString(),
            .platform = platform.toString(),
            .channel = channel.toString(),
            .saveNote = saveNote.toBool(),
            .enabled = enabled.toBool(),
        };
        const QUuid key(entry.id);
        if (key.isNull() || key.toString(QUuid::WithoutBraces) != entry.id ||
            !validate(entry).isEmpty() ||
            std::ranges::any_of(result, [&](const Action &other) {
                return other.id == entry.id ||
                       other.name.compare(entry.name, Qt::CaseInsensitive) == 0;
            }))
        {
            return makeUnexpected(
                u"The message actions file contains an invalid entry."_s);
        }
        result.push_back(std::move(entry));
    }
    return result;
}

ExpectedStr<void> writeActions(const QString &path, const Actions &actions)
{
    QJsonArray data;
    for (const auto &action : actions)
    {
        data.push_back(QJsonObject{
            {"id"_L1, action.id},
            {"name"_L1, action.name},
            {"format"_L1, action.format},
            {"platform"_L1, action.platform},
            {"channel"_L1, action.channel},
            {"saveNote"_L1, action.saveNote},
            {"enabled"_L1, action.enabled},
        });
    }
    const auto bytes =
        QJsonDocument(QJsonObject{{"version"_L1, 1}, {"actions"_L1, data}})
            .toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (bytes.size() > MAX_FILE_BYTES || !file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner |
                             QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
    {
        return makeUnexpected(u"Could not save message actions."_s);
    }
    return {};
}

ExpectedStr<void> editActions(const QString &path,
                              const std::optional<Action> &original,
                              const std::optional<Action> &replacement)
{
    if (path.isEmpty())
    {
        return makeUnexpected(u"The MuggyRino profile is unavailable."_s);
    }
    QLockFile lock(path + u".lock"_s);
    if (!lock.tryLock(0))
    {
        return makeUnexpected(
            u"Could not lock message actions for writing. Try again."_s);
    }
    auto actions = loadActions(path);
    if (!actions)
    {
        return makeUnexpected(actions.error());
    }
    auto position = actions->end();
    if (original)
    {
        position = std::ranges::find(*actions, original->id, &Action::id);
        if (position == actions->end() || *position != *original)
        {
            return makeUnexpected(
                u"This action changed elsewhere. Refresh and try again."_s);
        }
    }
    if (!replacement)
    {
        if (position != actions->end())
        {
            actions->erase(position);
        }
        return writeActions(path, *actions);
    }
    const auto problem = validate(*replacement);
    if (!problem.isEmpty())
    {
        return makeUnexpected(problem);
    }
    if (std::ranges::any_of(*actions, [&](const Action &other) {
            return other.id != replacement->id &&
                   other.name.compare(replacement->name, Qt::CaseInsensitive) ==
                       0;
        }))
    {
        return makeUnexpected(u"An action already uses that name."_s);
    }
    if (position == actions->end())
    {
        if (actions->size() >= MAX_ACTIONS)
        {
            return makeUnexpected(u"You can keep up to 24 message actions."_s);
        }
        actions->push_back(*replacement);
    }
    else
    {
        *position = *replacement;
    }
    return writeActions(path, *actions);
}

ExpectedStr<QString> formatAction(const Action &action,
                                  const SavedMessage &message)
{
    static const QRegularExpression fields(
        uR"(\{(time|channel|author|message|platform)\})"_s);
    const auto limit = action.saveNote ? MAX_NOTE_LENGTH : MAX_COPY_LENGTH;
    if (action.format.size() > MAX_TEMPLATE_LENGTH)
    {
        return makeUnexpected(u"The template is too long."_s);
    }

    QString output;
    qsizetype offset = 0;
    const QStringView source(action.format);
    auto matches = fields.globalMatch(action.format);
    while (matches.hasNext())
    {
        const auto match = matches.next();
        output += source.sliced(offset, match.capturedStart() - offset);
        const auto field = match.capturedView(1);
        if (field == u"time")
        {
            if (message.sentAt.isValid())
            {
                output += QLocale().toString(message.sentAt.toLocalTime(),
                                             QLocale::ShortFormat);
            }
        }
        else if (field == u"channel")
        {
            output += message.channel;
        }
        else if (field == u"author")
        {
            output += message.author;
        }
        else if (field == u"message")
        {
            output += message.text;
        }
        else
        {
            output += message.platform;
        }
        offset = match.capturedEnd();
        if (output.size() > limit)
        {
            break;
        }
    }
    if (output.size() <= limit)
    {
        output += source.sliced(offset);
    }
    if (output.size() > limit)
    {
        return makeUnexpected(
            action.saveNote
                ? u"The formatted note exceeds 1,024 characters."_s
                : u"The formatted message exceeds 65,536 characters."_s);
    }
    if (output.trimmed().isEmpty())
    {
        return makeUnexpected(
            u"The template produced empty text for this message."_s);
    }
    return output;
}

bool matchesScope(const Action &action, const SavedMessage &message)
{
    const auto comparison = message.platform == "YouTube"_L1
                                ? Qt::CaseSensitive
                                : Qt::CaseInsensitive;
    return action.enabled &&
           (action.platform.isEmpty() || action.platform == message.platform) &&
           (action.channel.isEmpty() ||
            action.channel.compare(message.channel, comparison) == 0);
}

void applyTheme(QWidget *dialog)
{
    const auto *theme = getTheme();
    if (theme == nullptr)
    {
        return;
    }
    auto palette = theme->palette;
    palette.setColor(QPalette::Window, theme->window.background);
    palette.setColor(QPalette::WindowText, theme->window.text);
    palette.setColor(QPalette::Base, theme->messages.backgrounds.regular);
    palette.setColor(QPalette::Text, theme->messages.textColors.regular);
    dialog->setPalette(palette);
}

void actionFeedback(QWidget *parent, const QString &text)
{
    QToolTip::showText(QCursor::pos(), text, parent);
}

void runAction(QWidget *parent, const QString &profileDirectory,
               const Action &action, SavedMessage message)
{
    auto formatted = formatAction(action, message);
    if (!formatted)
    {
        QMessageBox::warning(parent, u"Message action"_s, formatted.error());
        return;
    }
    if (!action.saveNote)
    {
        crossPlatformCopy(*formatted);
        actionFeedback(parent, u"Formatted message copied."_s);
        return;
    }

    message.note = *formatted;
    const auto saved = saveChatMessage(profileDirectory, std::move(message));
    if (!saved)
    {
        QMessageBox::warning(parent, u"Message action"_s, saved.error());
        return;
    }
    actionFeedback(
        parent, saved->note == *formatted
                    ? u"Saved to Saved Messages."_s
                    : u"Already saved. The existing private note was kept."_s);
}

bool showActionForm(QWidget *parent, const QString &path,
                    const std::optional<Action> &original,
                    const std::optional<SavedMessage> &sampleMessage)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(original ? u"Edit message action"_s
                                   : u"New message action"_s);
    dialog.resize(535, 480);
    applyTheme(&dialog);

    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    auto *name = new QLineEdit(&dialog);
    name->setMaxLength(MAX_LABEL_LENGTH);
    name->setText(original ? original->name : QString{});
    name->setPlaceholderText(u"Copy for clip notes"_s);
    auto *kind = new QComboBox(&dialog);
    kind->addItems(
        {u"Copy formatted text"_s, u"Save message with a private note"_s});
    kind->setCurrentIndex(original && original->saveNote ? 1 : 0);
    auto *platform = new QComboBox(&dialog);
    platform->addItem(u"All platforms"_s, QString{});
    for (const auto &item : PLATFORMS)
    {
        platform->addItem(item, item);
    }
    if (original)
    {
        platform->setCurrentIndex(platform->findData(original->platform));
    }
    auto *channel = new QLineEdit(&dialog);
    channel->setMaxLength(MAX_CHANNEL_LENGTH);
    channel->setPlaceholderText(u"All channels"_s);
    channel->setText(original ? original->channel : QString{});
    channel->setToolTip(
        u"Optional. Use the channel name as shown in Saved Messages."_s);
    auto *enabled = new QCheckBox(u"Show in the message menu"_s, &dialog);
    enabled->setChecked(!original || original->enabled);
    form->addRow(u"&Name"_s, name);
    form->addRow(u"&Action"_s, kind);
    form->addRow(u"&Platform"_s, platform);
    form->addRow(u"&Channel"_s, channel);
    form->addRow(enabled);
    layout->addLayout(form);

    auto *fields = new QLabel(
        u"Use {time}, {channel}, {author}, {message}, or {platform} in the template."_s,
        &dialog);
    fields->setWordWrap(true);
    layout->addWidget(fields);
    auto *format = new QPlainTextEdit(&dialog);
    format->setAccessibleName(u"Message action template"_s);
    const QString copyTemplate = u"[{time}] #{channel} · {author}: {message}"_s;
    const QString noteTemplate = u"Game tip · #{channel}"_s;
    format->setPlainText(original ? original->format : copyTemplate);
    layout->addWidget(format, 1);

    auto *preview = new QPlainTextEdit(&dialog);
    preview->setAccessibleName(u"Message action preview"_s);
    preview->setReadOnly(true);
    layout->addWidget(new QLabel(sampleMessage
                                     ? u"Preview with selected message"_s
                                     : u"Preview with a sample message"_s,
                                 &dialog));
    layout->addWidget(preview, 1);
    auto *status = new QLabel(&dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);

    const auto id = original
                        ? original->id
                        : QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto formValue = [&] {
        auto channelName = channel->text().trimmed();
        if (channelName.startsWith(u'#'))
        {
            channelName.remove(0, 1);
        }
        return Action{
            .id = id,
            .name = name->text().trimmed(),
            .format = format->toPlainText(),
            .platform = platform->currentData().toString(),
            .channel = channelName,
            .saveNote = kind->currentIndex() == 1,
            .enabled = enabled->isChecked(),
        };
    };
    const auto example = sampleMessage.value_or(SavedMessage{
        .platform = u"Twitch"_s,
        .channel = u"game_room"_s,
        .author = u"viewer"_s,
        .text = u"Hold jump to reach the higher ledge."_s,
        .sentAt = QDateTime(QDate(2026, 12, 10), QTime(18, 42)),
    });
    const auto updatePreview = [&] {
        const auto formatted = formatAction(formValue(), example);
        preview->setPlainText(formatted ? *formatted : formatted.error());
    };
    QObject::connect(format, &QPlainTextEdit::textChanged, &dialog,
                     updatePreview);
    QObject::connect(kind, &QComboBox::currentIndexChanged, &dialog, [&] {
        if (!original && (format->toPlainText() == copyTemplate ||
                          format->toPlainText() == noteTemplate))
        {
            format->setPlainText(kind->currentIndex() == 1 ? noteTemplate
                                                           : copyTemplate);
        }
        updatePreview();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (const auto result = editActions(path, original, formValue());
            !result)
        {
            status->setText(result.error());
            return;
        }
        dialog.accept();
    });
    updatePreview();
    name->setFocus();
    return dialog.exec() == QDialog::Accepted;
}

void showManager(QWidget *parent, const QString &directory,
                 std::optional<SavedMessage> sample = {})
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(u"My message actions"_s);
    dialog->resize(520, 365);
    applyTheme(dialog);

    auto *layout = new QVBoxLayout(dialog);
    auto *list = new QListWidget(dialog);
    list->setAccessibleName(u"Custom message actions"_s);
    list->setTextElideMode(Qt::ElideRight);
    layout->addWidget(list, 1);
    auto *status = new QLabel(dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *add = buttons->addButton(u"&New…"_s, QDialogButtonBox::ActionRole);
    auto *edit = buttons->addButton(u"&Edit…"_s, QDialogButtonBox::ActionRole);
    auto *remove =
        buttons->addButton(u"&Remove"_s, QDialogButtonBox::ActionRole);
    auto *refresh =
        buttons->addButton(u"Re&fresh"_s, QDialogButtonBox::ActionRole);
    for (auto *button : {add, edit, remove, refresh})
    {
        button->setAutoDefault(false);
    }
    layout->addWidget(buttons);

    const auto path = actionsPath(directory);
    const auto sync = [list, add, status, path] {
        const auto key =
            list->currentItem() == nullptr
                ? QString{}
                : list->currentItem()->data(Qt::UserRole).toString();
        list->clear();
        const auto actions = loadActions(path);
        if (!actions)
        {
            status->setText(actions.error());
            add->setEnabled(false);
            return;
        }
        add->setEnabled(actions->size() < MAX_ACTIONS);
        for (const auto &action : *actions)
        {
            QString label =
                action.name + (action.saveNote ? u"  ·  Save with note"_s
                                               : u"  ·  Copy text"_s);
            if (!action.enabled)
            {
                label += u"  ·  Hidden"_s;
            }
            auto *item = new QListWidgetItem(label, list);
            item->setData(Qt::UserRole, action.id);
            const auto scope =
                (action.platform.isEmpty() ? u"All platforms"_s
                                           : action.platform) +
                u" / "_s +
                (action.channel.isEmpty() ? u"All channels"_s : action.channel);
            item->setToolTip(scope.toHtmlEscaped());
            if (action.id == key)
            {
                list->setCurrentItem(item);
            }
        }
        if (list->currentItem() == nullptr && list->count() > 0)
        {
            list->setCurrentRow(0);
        }
        status->setText(
            actions->empty()
                ? u"Create an action to copy formatted text or save messages with your own notes."_s
                : u"Your enabled actions appear under My message actions when you right-click a chat message."_s);
    };
    const auto selected = [list, status, path]() -> std::optional<Action> {
        const auto *entry = list->currentItem();
        if (entry == nullptr)
        {
            return std::nullopt;
        }
        const auto actions = loadActions(path);
        if (!actions)
        {
            status->setText(actions.error());
            return std::nullopt;
        }
        const auto id = entry->data(Qt::UserRole).toString();
        const auto found = std::ranges::find(*actions, id, &Action::id);
        if (found == actions->end())
        {
            status->setText(u"This action was removed. Refresh the list."_s);
            return std::nullopt;
        }
        return *found;
    };
    const auto openEditor = [dialog, path, selected, sample, sync] {
        if (const auto action = selected();
            action && showActionForm(dialog, path, action, sample))
        {
            sync();
        }
    };
    edit->setEnabled(false);
    remove->setEnabled(false);
    QObject::connect(list, &QListWidget::currentItemChanged, dialog,
                     [edit, remove](const QListWidgetItem *item) {
                         edit->setEnabled(item != nullptr);
                         remove->setEnabled(item != nullptr);
                     });
    QObject::connect(list, &QListWidget::itemDoubleClicked, dialog, openEditor);
    QObject::connect(edit, &QPushButton::clicked, dialog, openEditor);
    QObject::connect(add, &QPushButton::clicked, dialog,
                     [dialog, path, sample, sync] {
                         if (showActionForm(dialog, path, std::nullopt, sample))
                         {
                             sync();
                         }
                     });
    QObject::connect(
        remove, &QPushButton::clicked, dialog,
        [dialog, path, selected, sync, status] {
            const auto action = selected();
            if (!action ||
                QMessageBox::question(dialog, u"Remove message action"_s,
                                      u"Remove this custom action?"_s,
                                      QMessageBox::Yes | QMessageBox::No,
                                      QMessageBox::No) != QMessageBox::Yes)
            {
                return;
            }
            if (const auto result = editActions(path, action, std::nullopt);
                !result)
            {
                status->setText(result.error());
                return;
            }
            sync();
        });
    QObject::connect(refresh, &QPushButton::clicked, dialog, sync);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    sync();
    list->setFocus();
    dialog->show();
}

}  // namespace

ExpectedStr<QString> formatMessageActionTemplate(const QString &format,
                                                  const SavedMessage &message,
                                                  bool privateNote)
{
    Action action;
    action.format = format;
    action.saveNote = privateNote;
    return formatAction(action, message);
}

void addCustomMessageActions(QMenu &menu, QWidget *parent,
                             const SavedMessage &message,
                             const QString &profileDirectory)
{
    auto *actionsMenu = menu.addMenu(u"My message actions"_s);
    const auto actions = loadActions(actionsPath(profileDirectory));
    if (actions)
    {
        for (const auto &action : *actions)
        {
            if (!matchesScope(action, message))
            {
                continue;
            }
            auto label = action.name;
            label.replace(u"&"_s, u"&&"_s);
            actionsMenu->addAction(
                label, parent, [parent, profileDirectory, action, message] {
                    runAction(parent, profileDirectory, action, message);
                });
        }
    }
    else
    {
        actionsMenu->addAction(u"Actions unavailable"_s)->setEnabled(false);
    }
    if (!actionsMenu->actions().isEmpty())
    {
        actionsMenu->addSeparator();
    }
    actionsMenu->addAction(
        u"Manage…"_s, parent, [parent, profileDirectory, message] {
            showManager(parent->window(), profileDirectory, message);
        });
}

void showCustomMessageActionsEditor(QWidget *parent,
                                    const QString &profileDirectory)
{
    showManager(parent, profileDirectory);
}

}  // namespace chatterino
