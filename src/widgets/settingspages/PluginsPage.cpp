// SPDX-FileCopyrightText: 2023 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#ifdef CHATTERINO_HAVE_PLUGINS
#    include "widgets/settingspages/PluginsPage.hpp"

#    include "Application.hpp"
#    include "common/Args.hpp"
#    include "controllers/accounts/AccountController.hpp"
#    include "controllers/plugins/Plugin.hpp"
#    include "controllers/plugins/PluginController.hpp"
#    include "singletons/Paths.hpp"
#    include "singletons/Settings.hpp"
#    include "util/Clipboard.hpp"
#    include "util/Helpers.hpp"
#    include "util/LayoutCreator.hpp"
#    include "util/RemoveScrollAreaBackground.hpp"
#    include "util/Variant.hpp"
#    include "widgets/PluginRepl.hpp"
#    include "widgets/settingspages/BackendBindings.hpp"
#    include "widgets/settingspages/SettingWidget.hpp"

#    include <QCheckBox>
#    include <QDialog>
#    include <QDialogButtonBox>
#    include <QFormLayout>
#    include <QGroupBox>
#    include <QLabel>
#    include <QObject>
#    include <QPlainTextEdit>
#    include <QPushButton>
#    include <QVBoxLayout>
#    include <QWidget>

namespace chatterino {
namespace {

void showPluginReview(QWidget *parent, const QString &id, const QString &name)
{
    auto *controller = getApp()->getPlugins();
    const auto approved = controller->approvedFiles(id);
    const auto current = controller->filesForReview(id);
    const bool restored = controller->isRunningApprovedCopy(id);
    auto *dialog = new QDialog(parent);
    dialog->setWindowTitle(QStringLiteral("Review plug-in change"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto *layout = new QVBoxLayout(dialog);
    auto *heading = new QLabel(
        restored ? QStringLiteral("%1 is running its last approved version").arg(name)
                 : QStringLiteral("%1 is paused").arg(name),
        dialog);
    heading->setWordWrap(true);
    heading->setTextFormat(Qt::PlainText);
    auto font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    layout->addWidget(heading);

    auto *status = new QLabel(
        current.isEmpty()
            ? QStringLiteral("MuggyRino couldn’t check the plug-in files. Restore the files, then open this review again.")
            : QStringLiteral("Review the file changes before running this version. Approve files from a source you trust."),
        dialog);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);

    if (!current.isEmpty())
    {
        QStringList changes;
        for (auto it = current.begin(); it != current.end(); ++it)
        {
            if (!approved.contains(it.key()))
            {
                changes.append(QStringLiteral("Added · %1").arg(it.key()));
            }
            else if (approved.value(it.key()) != it.value())
            {
                changes.append(QStringLiteral("Changed · %1").arg(it.key()));
            }
        }
        for (auto it = approved.begin(); it != approved.end(); ++it)
        {
            if (!current.contains(it.key()))
            {
                changes.append(QStringLiteral("Removed · %1").arg(it.key()));
            }
        }
        auto *files = new QPlainTextEdit(dialog);
        files->setReadOnly(true);
        files->setAccessibleName(QStringLiteral("Plug-in file changes"));
        files->setPlainText(changes.isEmpty()
                                ? QStringLiteral("The files match the last approved version.")
                                : changes.join(u'\n'));
        files->setMinimumWidth(0);
        layout->addWidget(files, 1);
    }

    auto *copy = new QPushButton(QStringLiteral("Copy details"), dialog);
    copy->setAutoDefault(false);
    QObject::connect(copy, &QPushButton::clicked, dialog, [copy] {
        copyMuggyRinoIssueDetails(MuggyRinoIssue::PlugInReview);
        copy->setText(QStringLiteral("Details copied"));
    });
    layout->addWidget(copy, 0, Qt::AlignLeft);

    if (!restored)
    {
        auto *restore = new QPushButton(QStringLiteral("Restore last approved version"), dialog);
        restore->setAutoDefault(false);
        restore->setEnabled(controller->hasApprovedCopy(id) && !getApp()->getArgs().safeMode);
        if (!restore->isEnabled())
        {
            restore->setToolTip(QStringLiteral("A saved copy is available after MuggyRino can read the approved files."));
        }
        QObject::connect(restore, &QPushButton::clicked, dialog,
                         [controller, dialog, id, status, restore] {
            if (controller->restoreApprovedCopy(id))
            {
                dialog->accept();
                return;
            }
            status->setText(QStringLiteral("MuggyRino couldn’t restore the saved version. The plug-in is paused."));
            restore->setEnabled(false);
        });
        layout->addWidget(restore);
    }

    auto *buttons = new QDialogButtonBox(dialog);
    auto *keepPaused = buttons->addButton(restored ? QStringLiteral("Close") : QStringLiteral("Keep paused"),
                                          QDialogButtonBox::RejectRole);
    auto *approve = buttons->addButton(QStringLiteral("Approve && reload"),
                                        QDialogButtonBox::AcceptRole);
    keepPaused->setDefault(true);
    approve->setAutoDefault(false);
    approve->setEnabled(!current.isEmpty() && !getApp()->getArgs().safeMode);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(approve, &QPushButton::clicked, dialog,
                     [controller, dialog, id, current, status, approve] {
        if (controller->approveChanges(id, current))
        {
            dialog->accept();
            return;
        }
        status->setText(QStringLiteral("Open the review again to check the latest files."));
        approve->setEnabled(false);
    });
    layout->addWidget(buttons);
    dialog->resize(430, current.isEmpty() ? 235 : 330);
    dialog->open();
}

}  // namespace

PluginsPage::PluginsPage()
    : scrollAreaWidget_(nullptr)
    , dataFrame_(nullptr)
{
    LayoutCreator<PluginsPage> layoutCreator(this);
    auto scrollArea = layoutCreator.emplace<QScrollArea>();

    auto widget = scrollArea.emplaceScrollAreaWidget();
    this->scrollAreaWidget_ = widget;
    removeScrollAreaBackground(scrollArea.getElement(), widget.getElement());

    auto layout = widget.setLayoutType<QVBoxLayout>();

    {
        auto group = layout.emplace<QGroupBox>("General plugin settings");
        this->generalGroup = group.getElement();
        auto groupLayout = group.setLayoutType<QFormLayout>();
        auto *scaryLabel = new QLabel(
            "Plugins can expand functionality of "
            "Chatterino. They can be made in Lua. This functionality is "
            "still in public alpha stage. Use ONLY the plugins you trust. "
            "The permission system is best effort, always "
            "assume plugins can bypass permissions and can execute "
            "arbitrary code. To see how to create plugins " +
            formatRichNamedLink("https://github.com/Chatterino/chatterino2/"
                                "blob/master/docs/wip-plugins.md",
                                "look at the manual") +
            ".");
        scaryLabel->setWordWrap(true);
        scaryLabel->setOpenExternalLinks(true);
        groupLayout->addRow(scaryLabel);

        auto *description =
            new QLabel("You can load plugins by putting them into " +
                       formatRichNamedLink(
                           "file:///" + getApp()->getPaths().pluginsDirectory,
                           "the Plugins directory") +
                       ". Each one is a new directory.");
        description->setOpenExternalLinks(true);
        description->setWordWrap(true);
        description->setStyleSheet("color: #bbb");
        groupLayout->addRow(description);

        auto *box = this->createCheckBox("Enable plugins",
                                         getSettings()->pluginsEnabled);
        QObject::connect(box, &QCheckBox::released, [this]() {
            this->rebuildContent();
        });
        groupLayout->addRow(box);
        if (getApp()->getArgs().safeMode)
        {
            box->setEnabled(false);
            auto *disabledLabel = new QLabel(this);
            disabledLabel->setText("Plugins will not be fully loaded because "
                                   "Chatterino is in safe mode. You can still "
                                   "enable and disable them.");
            groupLayout->addRow(disabledLabel);
        }

        if (getSettings()->pluginRepl.enabled)
        {
            groupLayout->addRow(SettingWidget::fontButton(
                "REPL font", getSettings()->pluginRepl.fontFamily,
                &PluginRepl::currentFont, [](const QFont &font) {
                    getSettings()->pluginRepl.fontFamily = font.family();
                    getSettings()->pluginRepl.fontSize = font.pointSize();
                    getSettings()->pluginRepl.fontStyle = font.styleName();
                }));
        }
    }

    layout.emplace<BackendBindings>(getApp()->getPaths().miscDirectory);

    this->managedConnections_.managedConnect(
        getApp()->getPlugins()->onPluginsUpdated, [this] {
            this->rebuildContent();
        });
    getSettings()->enabledPlugins.connect(
        [this] {
            this->rebuildContent();
        },
        this->managedConnections_);
}

bool PluginsPage::filterElements(const QString &query)
{
    return SettingsPage::filterElements(query) ||
           QStringLiteral("Backend bindings JSON endpoint")
               .contains(query, Qt::CaseInsensitive);
}

void PluginsPage::rebuildContent()
{
    if (this->dataFrame_ != nullptr)
    {
        this->dataFrame_->deleteLater();
        this->dataFrame_ = nullptr;
    }
    auto frame = LayoutCreator<QFrame>(new QFrame(this));
    this->dataFrame_ = frame.getElement();
    this->scrollAreaWidget_.append(this->dataFrame_);
    auto layout = frame.setLayoutType<QVBoxLayout>();
    layout->setParent(this->dataFrame_);
    for (const auto &[id, plugin] : getApp()->getPlugins()->allPlugins())
    {
        const auto &meta = std::visit(variant::Overloaded{
                                          [&](const PluginPtr &plugin) {
                                              return plugin->meta;
                                          },
                                          [&](const UnloadedPlugin &plugin) {
                                              return plugin.meta;
                                          },
                                      },
                                      plugin);

        auto groupHeaderText =
            QString("%1 (%2, from %3)")
                .arg(meta.name,
                     QString::fromStdString(meta.version.to_string()), id);
        auto groupBox = layout.emplace<QGroupBox>(groupHeaderText);
        groupBox->setParent(this->dataFrame_);

        auto pluginEntry = groupBox.setLayoutType<QFormLayout>();
        pluginEntry->setParent(groupBox.getElement());
        pluginEntry->setRowWrapPolicy(QFormLayout::WrapLongRows);
        auto *controller = getApp()->getPlugins();
        const bool needsReview = controller->needsReview(id);
        if (needsReview)
        {
            auto *state = new QLabel(
                controller->isRunningApprovedCopy(id)
                    ? QStringLiteral("Plug-in changed · Running last approved version")
                    : QStringLiteral("Plug-in changed · Paused"),
                this->dataFrame_);
            state->setWordWrap(true);
            pluginEntry->addRow(state);
            auto *review = new QPushButton(QStringLiteral("Review change…"), this->dataFrame_);
            QObject::connect(review, &QPushButton::clicked, this,
                             [this, id, name = meta.name] {
                showPluginReview(this->window(), id, name);
            });
            pluginEntry->addRow(review);
        }

        if (!meta.isValid())
        {
            QString errors = "<ul>";
            for (const auto &err : meta.errors)
            {
                errors += "<li>" + err.toHtmlEscaped() + "</li>";
            }
            errors += "</ul>";

            auto *warningLabel = new QLabel("There were errors while loading "
                                            "metadata for this plugin:" +
                                                errors,
                                            this->dataFrame_);
            warningLabel->setTextFormat(Qt::RichText);
            warningLabel->setStyleSheet("color: #f00");
            pluginEntry->addRow(warningLabel);
        }

        auto *description = new QLabel(meta.description, this->dataFrame_);
        description->setTextFormat(Qt::PlainText);
        description->setWordWrap(true);
        description->setStyleSheet("color: #bbb");
        pluginEntry->addRow(description);

        QString authorsTxt;
        for (const auto &author : meta.authors)
        {
            if (!authorsTxt.isEmpty())
            {
                authorsTxt += ", ";
            }

            authorsTxt += author;
        }
        auto *authors = new QLabel(authorsTxt, this->dataFrame_);
        authors->setTextFormat(Qt::PlainText);
        authors->setWordWrap(true);
        pluginEntry->addRow("Authors", authors);

        if (!meta.homepage.isEmpty())
        {
            auto *homepage =
                new QLabel(formatRichLink(meta.homepage), this->dataFrame_);
            homepage->setOpenExternalLinks(true);
            pluginEntry->addRow("Homepage", homepage);
        }
        auto *license = new QLabel(meta.license, this->dataFrame_);
        license->setTextFormat(Qt::PlainText);
        pluginEntry->addRow("License", license);

        if (const auto *oValidPlugin = std::get_if<PluginPtr>(&plugin))
        {
            const auto &validPlugin = *oValidPlugin;

            if (!validPlugin->error().isNull())
            {
                auto *errorLabel = new QLabel(
                    "There was an error while loading this plugin: " +
                        validPlugin->error(),
                    this->dataFrame_);
                errorLabel->setStyleSheet("color: #f00");
                errorLabel->setWordWrap(true);
                pluginEntry->addRow(errorLabel);
            }

            QString commandsTxt;
            for (const auto &cmdName : validPlugin->listRegisteredCommands())
            {
                if (!commandsTxt.isEmpty())
                {
                    commandsTxt += ", ";
                }

                commandsTxt += cmdName;
            }
            pluginEntry->addRow("Commands",
                                new QLabel(commandsTxt, this->dataFrame_));
        }

        if (!meta.permissions.empty())
        {
            QString perms = "<ul>";
            for (const auto &perm : meta.permissions)
            {
                perms += "<li>" + perm.toHtml() + "</li>";
            }
            perms += "</ul>";

            auto *lbl =
                new QLabel("Required permissions:" + perms, this->dataFrame_);
            lbl->setTextFormat(Qt::RichText);
            pluginEntry->addRow(lbl);
        }

        QString toggleTxt = "Enable";
        if (PluginController::isPluginEnabled(id))
        {
            toggleTxt = "Disable";
        }

        auto *toggleButton = new QPushButton(toggleTxt, this->dataFrame_);
        QObject::connect(toggleButton, &QPushButton::pressed, [name = id]() {
            QStringList val = getSettings()->enabledPlugins;
            if (PluginController::isPluginEnabled(name))
            {
                val.removeAll(name);
            }
            else
            {
                val.push_back(name);
            }
            getSettings()->enabledPlugins.setValue(val);
            getApp()->getPlugins()->reload(name);
        });
        pluginEntry->addRow(toggleButton);
        if (meta.isValid())
        {
            toggleButton->setEnabled(true);
        }
        else
        {
            toggleButton->setEnabled(false);
        }

        auto *reloadButton = new QPushButton("Reload", this->dataFrame_);
        QObject::connect(reloadButton, &QPushButton::pressed, [name = id]() {
            getApp()->getPlugins()->reload(name);
        });
        pluginEntry->addRow(reloadButton);
        if (needsReview || getApp()->getArgs().safeMode)
        {
            reloadButton->setEnabled(false);
        }

        if (getSettings()->pluginRepl.enabled &&
            std::holds_alternative<PluginPtr>(plugin))
        {
            auto *replButton = new QPushButton("Open REPL", this->dataFrame_);
            QObject::connect(replButton, &QPushButton::clicked, [id]() {
                auto *repl = new PluginRepl(id);
                repl->show();
            });
            pluginEntry->addRow(replButton);
        }
    }
}

}

#endif
