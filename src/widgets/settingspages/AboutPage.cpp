// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/AboutPage.hpp"
#include "util/AppImageLauncher.hpp"
#include "widgets/dialogs/AppImageSetupDialog.hpp"

#include "Application.hpp"
#include "common/Common.hpp"
#include "common/QLogging.hpp"
#include "common/Version.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "singletons/MuggyRinoUpdater.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Clipboard.hpp"
#include "util/LayoutCreator.hpp"
#include "util/RemoveScrollAreaBackground.hpp"
#include "widgets/BasePopup.hpp"
#include "widgets/Window.hpp"
#include "widgets/dialogs/ChatTriageTools.hpp"
#include "widgets/dialogs/HistoryPowerTools.hpp"
#include "widgets/dialogs/MuggyRinoSetupSupport.hpp"
#include "widgets/dialogs/PowerCommandPalette.hpp"
#include "widgets/dialogs/SavedMessagesDialog.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/dialogs/TestDriveDialog.hpp"
#include "widgets/layout/FlowLayout.hpp"
#include "widgets/settingspages/AboutHero.hpp"
#include "widgets/dialogs/MuggyRinoReleaseCheck.hpp"

#include <QDesktopServices>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringBuilder>
#include <QTextEdit>
#include <QTextStream>
#include <QSysInfo>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace chatterino {

constexpr QStringView LINK_CHATTERINO_FEATURES =
    u"https://chatterino.com/#features";

namespace {

QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QString architectureName()
{
    const auto architecture = QSysInfo::currentCpuArchitecture();
#ifdef Q_OS_MACOS
    if (architecture == QLatin1StringView("arm64"))
    {
        return QStringLiteral("Apple Silicon");
    }
#endif
    return architecture;
}

QString buildDetails()
{
    const auto &version = Version::instance();
    QStringList lines{
        QStringLiteral("MuggyRino %1").arg(version.version()),
        QStringLiteral("Operating system  %1").arg(QSysInfo::prettyProductName()),
        QStringLiteral("Architecture  %1").arg(QSysInfo::currentCpuArchitecture()),
        QStringLiteral("Qt runtime  %1").arg(QString::fromLatin1(qVersion())),
        QStringLiteral("Release channel  %1").arg(version.updateChannel()),
    };
    if (!version.dateOfBuild().isEmpty())
    {
        lines.append(QStringLiteral("Build date  %1").arg(version.dateOfBuild()));
    }
    if (!version.commitHash().isEmpty())
    {
        lines.append(QStringLiteral("Source revision  %1%2")
                         .arg(version.commitHash(), version.isModified()
                                                       ? QStringLiteral(" (local changes)")
                                                       : QString{}));
    }
    const auto buildTags = version.buildTags();
    if (!buildTags.isEmpty())
    {
        lines.append(QStringLiteral("Build options  %1")
                         .arg(buildTags.join(QStringLiteral(", "))));
    }
#ifdef Q_OS_LINUX
    lines.append(QStringLiteral("Window system  %1")
                     .arg(QGuiApplication::platformName()));
#endif
    if (!version.isSupportedOS())
    {
        lines.append(QStringLiteral("This operating system is unsupported."));
    }
    return lines.join(u'\n');
}

void showBuildDetails(QWidget *parent)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("MuggyRino build details"));
    dialog->resize(484, 325);
    auto *layout = new QVBoxLayout(dialog);
    auto *description = plainLabel(
        QStringLiteral("Preview the build and system information before copying it."),
        dialog);
    layout->addWidget(description);
    const auto details = buildDetails();
    auto *preview = new QPlainTextEdit(details, dialog);
    preview->setReadOnly(true);
    preview->setAccessibleName(QStringLiteral("Build information preview"));
    layout->addWidget(preview, 1);
    auto *feedback = plainLabel(QStringLiteral("Copy only these details to your clipboard."), dialog);
    layout->addWidget(feedback);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *copy = buttons->addButton(QStringLiteral("Copy build info"),
                                   QDialogButtonBox::ActionRole);
    QObject::connect(copy, &QPushButton::clicked, dialog, [details, feedback] {
        crossPlatformCopy(details);
        feedback->setText(QStringLiteral("Build info copied."));
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::reject);
    layout->addWidget(buttons);
    dialog->show();
}

QPushButton *actionButton(FlowLayout &layout, const QString &label,
                          const QString &tooltip)
{
    auto *button = new QPushButton(label);
    button->setAutoDefault(false);
    button->setToolTip(tooltip);
    layout.addWidget(button);
    return button;
}

void revealDirectory(const QString &directory, QLabel &feedback)
{
    if (directory.isEmpty() || !QFileInfo(directory).isDir())
    {
        feedback.setText(QStringLiteral("That folder isn’t available yet."));
        feedback.show();
        return;
    }
    const auto opened = QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
    feedback.setText(opened ? QString{} : QStringLiteral("Couldn’t open that folder."));
    feedback.setVisible(!opened);
}

}  // namespace

AboutPage::AboutPage()
{
    LayoutCreator<AboutPage> layoutCreator(this);

    auto scroll = layoutCreator.emplace<QScrollArea>();
    auto widget = scroll.emplaceScrollAreaWidget();
    removeScrollAreaBackground(scroll.getElement(), widget.getElement());

    auto *layout = widget.setLayoutType<QVBoxLayout>().getElement();
    layout->setContentsMargins(14, 14, 14, 16);
    layout->setSpacing(12);
    const auto activeChatWindow = [] {
        return getApp()->getWindows()->getLastSelectedWindow();
    };
    auto *hero = new AboutHero(
        QStringLiteral("Version %1 · %2").arg(Version::instance().version(),
                                              architectureName()),
        widget.getElement());
    layout->addWidget(hero);

    {
        auto *section = new QGroupBox(QStringLiteral("Quick access"), widget.getElement());
        auto *sectionLayout = new QVBoxLayout(section);
        auto *shortcut = plainLabel({}, section);
        sectionLayout->addWidget(shortcut);
        auto *actions = new FlowLayout(FlowLayout::Options{0, 8, 8});
        sectionLayout->addLayout(actions);
        auto *gettingStarted = actionButton(
            *actions, QStringLiteral("Getting started…"),
            QStringLiteral("Open a chat or bring tabs and appearance from another fork."));
        QObject::connect(gettingStarted, &QPushButton::clicked, this, [activeChatWindow] {
            if (auto *window = activeChatWindow())
            {
                showMuggyRinoWelcome(window);
            }
        });
        auto *testDrive = actionButton(*actions, QStringLiteral("Test Drive…"),
                                       QStringLiteral("Try a different look in two sample chats."));
        QObject::connect(testDrive, &QPushButton::clicked, this, [this] {
            showTestDrive(this->window());
        });
        auto *whatsNew = actionButton(*actions, QStringLiteral("What’s new…"),
                                     QStringLiteral("See recent changes and open your pre-update workspace."));
        QObject::connect(whatsNew, &QPushButton::clicked, this, [activeChatWindow] {
            if (auto *window = activeChatWindow())
            {
                showMuggyRinoWhatsNew(window);
            }
        });
        auto *installHelp = actionButton(*actions, QStringLiteral("Fix my install…"),
                                         QStringLiteral("See how MuggyRino was installed and find the correct update."));
        QObject::connect(installHelp, &QPushButton::clicked, this, [this] {
            showMuggyRinoInstallHelp(this->window());
        });
        if (!appimage::runningImage().isEmpty())
        {
            auto *appImage = actionButton(*actions, QStringLiteral("AppImage setup…"),
                                          QStringLiteral("Add this copy of MuggyRino to your app menu."));
            QObject::connect(appImage, &QPushButton::clicked, this,
                             [this] { showAppImageSetup(this->window()); });
        }
        auto *palette = actionButton(*actions, QStringLiteral("Command Palette…"),
                                     QStringLiteral("Find tools, run a command, or build your own shortcuts."));
        QObject::connect(palette, &QPushButton::clicked, this, [this, activeChatWindow] {
            if (auto *chatWindow = activeChatWindow())
            {
                showPowerCommandPalette(chatWindow, std::nullopt, nullptr,
                                        this->window());
            }
        });
        const auto updateShortcut = [shortcut] {
            const auto sequence = getApp()->getHotkeys()->getDisplaySequence(
                HotkeyCategory::Window, QStringLiteral("openPowerCommandPalette"));
            shortcut->setText(sequence.isEmpty()
                                  ? QStringLiteral("Use Command Palette to find tools and manage your own commands.")
                                  : QStringLiteral("Press %1 in chat to find tools and run commands.")
                                        .arg(sequence.toString(QKeySequence::NativeText)));
        };
        updateShortcut();
        this->managedConnections_.managedConnect(getApp()->getHotkeys()->onItemsUpdated,
                                                 updateShortcut);
        auto *saved = actionButton(*actions, QStringLiteral("Saved Messages…"),
                                   QStringLiteral("Search your saved chat messages and private notes."));
        QObject::connect(saved, &QPushButton::clicked, this, [this] {
            SavedMessagesDialog::showFor(this->window());
        });
        auto *history = actionButton(*actions, QStringLiteral("Search local chat…"),
                                     QStringLiteral("Find messages in chat logs recorded by this profile."));
        QObject::connect(history, &QPushButton::clicked, this, [this] {
            showGlobalLocalHistory(this->window());
        });
        auto *inbox = actionButton(*actions, QStringLiteral("Personal Inbox…"),
                                   QStringLiteral("Review matches or set rules for new chat messages."));
        QObject::connect(inbox, &QPushButton::clicked, this, [this, activeChatWindow] {
            auto *parent = this->window();
            if (auto *chatWindow = activeChatWindow())
            {
                parent = chatWindow;
            }
            showPersonalInbox(parent);
        });
        auto *appearance = actionButton(*actions, QStringLiteral("Customize appearance"),
                                        QStringLiteral("Open theme, typography, and wallpaper settings."));
        QObject::connect(appearance, &QPushButton::clicked, this, [this] {
            if (auto *settings = dynamic_cast<SettingsDialog *>(this->window()))
            {
                settings->showCustomizationPage();
            }
        });
        layout->addWidget(section);
    }

    {
        auto *section = new QGroupBox(QStringLiteral("Updates and support"), widget.getElement());
        auto *sectionLayout = new QVBoxLayout(section);
        auto &updater = MuggyRinoUpdater::instance();
        auto *updateStatus = plainLabel(updater.statusSummary(), section);
        sectionLayout->addWidget(updateStatus);
        if (updater.isConfigured())
        {
            sectionLayout->addWidget(this->createCheckBox(
                QStringLiteral("Check for updates automatically"),
                getSettings()->muggyAutomaticUpdateChecks));
        }
        this->managedConnections_.managedConnect(updater.changed, [updateStatus] {
            updateStatus->setText(MuggyRinoUpdater::instance().statusSummary());
        });
        auto *actions = new FlowLayout(FlowLayout::Options{0, 8, 8});
        sectionLayout->addLayout(actions);
        auto *updates = actionButton(*actions, updater.isConfigured()
                                                   ? QStringLiteral("Check for updates…")
                                                   : QStringLiteral("Update information…"),
                                     QStringLiteral("View the update status for this MuggyRino build."));
        QObject::connect(updates, &QPushButton::clicked, this, [this] {
            auto &updater = MuggyRinoUpdater::instance();
            updater.showDialog(this->window(), updater.isConfigured());
        });
        auto *verify = actionButton(*actions, QStringLiteral("Verify installer…"),
                                    QStringLiteral("Check a package against MuggyRino’s signed GitHub build records."));
        QObject::connect(verify, &QPushButton::clicked, this, [this] {
            showMuggyRinoReleaseCheck(this->window());
        });
        auto *diagnostics = actionButton(*actions, QStringLiteral("Build details…"),
                                         QStringLiteral("Preview version, system, and build information before copying."));
        QObject::connect(diagnostics, &QPushButton::clicked, this, [this] {
            showBuildDetails(this->window());
        });
        auto *settingsFolder = actionButton(*actions, QStringLiteral("Open settings folder"),
                                            QStringLiteral("Reveal this MuggyRino profile’s settings files."));
        auto *logsFolder = actionButton(*actions, QStringLiteral("Open chat logs folder"),
                                        QStringLiteral("Reveal the active folder for locally recorded chat logs."));
        auto *feedback = plainLabel({}, section);
        feedback->hide();
        sectionLayout->addWidget(feedback);
        QObject::connect(settingsFolder, &QPushButton::clicked, this, [feedback] {
            revealDirectory(getApp()->getPaths().settingsDirectory, *feedback);
        });
        QObject::connect(logsFolder, &QPushButton::clicked, this, [feedback] {
            const auto custom = getSettings()->logPath.getValue();
            revealDirectory(custom.isEmpty() ? getApp()->getPaths().messageLogDirectory : custom,
                            *feedback);
        });
        layout->addWidget(section);
    }

    auto *creditsButton = new QToolButton(widget.getElement());
    creditsButton->setText(QStringLiteral("Credits and licenses"));
    creditsButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    creditsButton->setArrowType(Qt::RightArrow);
    creditsButton->setCheckable(true);
    layout->addWidget(creditsButton, 0, Qt::AlignLeft);
    auto *credits = new QWidget(widget.getElement());
    credits->hide();
    layout->addWidget(credits);
    QObject::connect(creditsButton, &QToolButton::toggled, this,
                     [this, creditsButton, credits](bool open) {
        if (open && !credits->layout())
        {
            this->populateCredits(credits);
        }
        creditsButton->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        credits->setVisible(open);
    });
    layout->addStretch(1);
}

bool AboutPage::filterElements(const QString &query)
{
    static constexpr QStringView topics = u"MuggyRino About version build details copy diagnostics "
                                    u"updates check releases command palette shortcuts saved messages "
                                    u"search chat history logs folder settings customize appearance "
                                    u"personal inbox credits contributors licenses open source";
    const auto words = query.simplified().split(u' ', Qt::SkipEmptyParts);
    return std::ranges::all_of(words, [](const auto &word) {
        return topics.contains(word, Qt::CaseInsensitive);
    });
}

void AboutPage::populateCredits(QWidget *container)
{
    LayoutCreator<QWidget> widgets(container);
    auto layout = widgets.setLayoutType<QVBoxLayout>();
    layout.getElement()->setContentsMargins(0, 0, 0, 0);
    {

        auto aboutChatterino = layout.emplace<QGroupBox>("Project and community");
        {
            auto l = aboutChatterino.emplace<QVBoxLayout>();

            l.emplace<QLabel>(QStringLiteral("MuggyRino builds on Chatterino and Moltorino."));

            l.emplace<QLabel>("Chatterino Wiki can be found <a href=\"" % LINK_CHATTERINO_WIKI % "\">here</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("All about Chatterino's <a href=\"" % LINK_CHATTERINO_FEATURES % "\">features</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("Join the official Chatterino <a href=\"" % LINK_CHATTERINO_DISCORD % "\">Discord</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("Join the official 7TV <a href=\"" % LINK_SEVENTV_DISCORD % "\">Discord</a>")->setOpenExternalLinks(true);

        }

        auto licenses =
            layout.emplace<QGroupBox>("Open source software used...");
        {
            auto form = licenses.emplace<QFormLayout>();

            addLicense(form.getElement(), "Qt Framework", "https://www.qt.io",
                       ":/licenses/qt_lgpl-3.0.txt");
            addLicense(form.getElement(), "Boost", "https://www.boost.org/",
                       ":/licenses/boost_boost.txt");
            addLicense(form.getElement(), "LibCommuni",
                       "https://github.com/communi/libcommuni",
                       ":/licenses/libcommuni_BSD3.txt");
            addLicense(form.getElement(), "OpenSSL", "https://www.openssl.org/",
                       ":/licenses/openssl.txt");
            addLicense(form.getElement(), "RapidJson", "https://rapidjson.org/",
                       ":/licenses/rapidjson.txt");
            addLicense(form.getElement(), "Pajlada/Settings",
                       "https://github.com/pajlada/settings",
                       ":/licenses/pajlada_settings.txt");
            addLicense(form.getElement(), "Pajlada/Signals",
                       "https://github.com/pajlada/signals",
                       ":/licenses/pajlada_signals.txt");
            addLicense(form.getElement(), "Pajlada/Serialize",
                       "https://github.com/pajlada/serialize",
                       ":/licenses/pajlada_serialize.txt");
#ifndef NO_QTKEYCHAIN
            addLicense(form.getElement(), "QtKeychain",
                       "https://github.com/frankosterfeld/qtkeychain",
                       ":/licenses/qtkeychain.txt");
#endif
            addLicense(form.getElement(), "lrucache",
                       "https://github.com/lamerman/cpp-lru-cache",
                       ":/licenses/lrucache.txt");
            addLicense(form.getElement(), "magic_enum",
                       "https://github.com/Neargye/magic_enum",
                       ":/licenses/magic_enum.txt");
            addLicense(form.getElement(), "semver",
                       "https://github.com/Neargye/semver",
                       ":/licenses/semver.txt");
            addLicense(form.getElement(), "miniaudio",
                       "https://github.com/mackron/miniaudio",
                       ":/licenses/miniaudio.txt");
#ifdef CHATTERINO_HAVE_PLUGINS
            addLicense(form.getElement(), "lua", "https://lua.org",
                       ":/licenses/lua.txt");
#endif
#ifdef CHATTERINO_WITH_CRASHPAD
            addLicense(form.getElement(), "sentry-crashpad",
                       "https://github.com/getsentry/crashpad",
                       ":/licenses/crashpad.txt");
#endif
            addLicense(form.getElement(), "Fluent icons",
                       "https://github.com/microsoft/fluentui-system-icons",
                       ":/licenses/fluenticons.txt");
            addLicense(form.getElement(), "Gabarito",
                       "https://github.com/google/fonts/tree/main/ofl/gabarito",
                       ":/fonts/Gabarito/OFL.txt");
            addLicense(form.getElement(), "Keychain",
                       "https://github.com/hrantzsch/keychain",
                       ":/licenses/keychain.txt");
            addLicense(form.getElement(), "KImageFormats",
                       "https://invent.kde.org/frameworks/kimageformats",
                       ":/licenses/kimageformats.txt");
#ifdef CHATTERINO_USING_NONSTD_EXPECTED
            addLicense(form.getElement(), "expected-lite",
                       "https://github.com/martinmoene/expected-lite",
                       ":/licenses/expected-lite.txt");
#endif
            addLicense(form.getElement(), "certify",
                       "https://github.com/djarek/certify",
                       ":/licenses/certify.txt");
#ifdef CHATTERINO_USING_HOWARD_HINNANTS_DATE
            addLicense(form.getElement(), "Howard Hinnant's date.h",
                       "https://github.com/HowardHinnant/date",
                       ":/licenses/howard-hinnant-date.txt");
#endif
            addLicense(form.getElement(), "{fmt}", "https://fmt.dev",
                       ":/licenses/fmtlib.txt");
            addLicense(form.getElement(), "Unicode",
                       "https://www.unicode.org/copyright.html",
                       ":/licenses/unicode.txt");
#ifdef CHATTERINO_WITH_SPELLCHECK
            addLicense(form.getElement(), "Hunspell",
                       "https://hunspell.github.io", ":/licenses/hunspell.txt");
            addLicense(form.getElement(), "English dictionary (SCOWL)",
                       "https://wordlist.aspell.net/",
                       ":/licenses/english-dictionary.txt");
#endif
#ifdef MOLTORINO_VELOPACK_ENABLED
            addLicense(form.getElement(), "Velopack", "https://velopack.io",
                       ":/licenses/velopack.txt");
#endif
        }

        auto attributions = layout.emplace<QGroupBox>("Attributions...");
        {
            auto l = attributions.emplace<QVBoxLayout>();

            l.emplace<QLabel>("Twemoji emojis provided by <a href=\"https://github.com/twitter/twemoji\">Twitter's Twemoji</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("Facebook emojis provided by <a href=\"https://facebook.com\">Facebook</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("Apple emojis provided by <a href=\"https://apple.com\">Apple</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("Google emojis provided by <a href=\"https://google.com\">Google</a>")->setOpenExternalLinks(true);
            l.emplace<QLabel>("Emoji datasource provided by <a href=\"https://www.iamcal.com/\">Cal Henderson</a> "
                              "(<a href=\"https://github.com/iamcal/emoji-data/blob/master/LICENSE\">show license</a>)")->setOpenExternalLinks(true);

        }

        auto contributors = layout.emplace<QGroupBox>("People");
        {
            auto l = contributors.emplace<FlowLayout>();

            QFile contributorsFile(":/contributors.txt");
            if (!contributorsFile.open(QFile::ReadOnly))
            {
                assert(false && "Resources not loaded");
                qCWarning(chatterinoWidget) << "Resources not loaded";
            }

            QTextStream stream(&contributorsFile);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#else
            stream.setCodec("UTF-8");
#endif

            QString line;

            while (stream.readLineInto(&line))
            {
                if (line.isEmpty() || line.startsWith('#'))
                {
                    continue;
                }

                if (line.startsWith(u"@header"))
                {
                    if (l->count() != 0)
                    {
                        l->addLinebreak(20);
                    }
                    auto *label = new QLabel(QStringLiteral("<h1>%1</h1>")
                                                 .arg(line.mid(8).trimmed()));
                    l->addWidget(label);
                    l->addLinebreak(8);
                    continue;
                }

                QStringList contributorParts = line.split("|");

                if (contributorParts.size() != 3)
                {
                    qCWarning(chatterinoWidget)
                        << "Missing parts in line" << line;
                    continue;
                }

                QString username = contributorParts[0].trimmed();
                QString url = contributorParts[1].trimmed();
                QString avatarUrl = contributorParts[2].trimmed();

                auto *usernameLabel =
                    new QLabel("<a href=\"" + url + "\">" + username + "</a>");
                usernameLabel->setOpenExternalLinks(true);
                usernameLabel->setToolTip(url);

                auto contributorBox2 = l.emplace<QVBoxLayout>();

                const auto addAvatar = [&] {
                    auto *avatar = new QLabel();
                    QPixmap avatarPixmap;
                    if (avatarUrl.isEmpty())
                    {

                        avatarPixmap.load(":/avatars/anon.png");
                    }
                    else
                    {
                        avatarPixmap.load(avatarUrl);
                    }

                    avatar->setPixmap(avatarPixmap);
                    avatar->setFixedSize(64, 64);
                    avatar->setScaledContents(true);
                    contributorBox2->addWidget(avatar, 0, Qt::AlignCenter);
                };

                const auto addLabels = [&] {
                    auto *labelBox = new QVBoxLayout();
                    contributorBox2->addLayout(labelBox);

                    labelBox->addWidget(usernameLabel, 0, Qt::AlignCenter);
                };

                addAvatar();
                addLabels();
            }
        }
    }

}

void AboutPage::addLicense(QFormLayout *form, const QString &name,
                           const QString &website, const QString &licenseLink)
{
    auto *a = new QLabel("<a href=\"" + website + "\">" + name + "</a>");
    a->setOpenExternalLinks(true);
    auto *b = new QLabel("<a href=\"" + licenseLink + "\">show license</a>");
    QObject::connect(
        b, &QLabel::linkActivated, [parent = this, name, licenseLink] {
            auto *window = new BasePopup(
                {
                    BaseWindow::EnableCustomFrame,
                    BaseWindow::DisableLayoutSave,
                    BaseWindow::BoundsCheckOnShow,
                },
                parent);
            window->setWindowTitle("MuggyRino · License for " + name);
            window->setAttribute(Qt::WA_DeleteOnClose);
            auto *layout = new QVBoxLayout();
            auto *edit = new QTextEdit;

            QFile file(licenseLink);
            if (!file.open(QIODevice::ReadOnly))
            {
                assert(false && "License not found");
                qCWarning(chatterinoWidget)
                    << "License not found" << licenseLink;
            }
            edit->setPlainText(QString::fromUtf8(file.readAll()));
            edit->setReadOnly(true);

            layout->addWidget(edit);

            window->getLayoutContainer()->setLayout(layout);
            window->show();
        });

    form->addRow(a, b);
}

}
