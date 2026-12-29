// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/SettingsDialog.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "controllers/commands/CommandController.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/LayoutCreator.hpp"
#include "widgets/BaseWindow.hpp"
#include "widgets/helper/SettingsDialogTab.hpp"
#include "widgets/helper/SettingsTheme.hpp"
#include "widgets/settingspages/AboutPage.hpp"
#include "widgets/settingspages/AccountsPage.hpp"
#include "widgets/settingspages/BackupSharingPage.hpp"
#include "widgets/settingspages/CommandPage.hpp"
#include "widgets/settingspages/CustomizationPage.hpp"
#include "widgets/settingspages/ExternalToolsPage.hpp"
#include "widgets/settingspages/FiltersPage.hpp"
#include "widgets/settingspages/GeneralPage.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/HighlightingPage.hpp"
#include "widgets/settingspages/IgnoresPage.hpp"
#include "widgets/settingspages/KeyboardSettingsPage.hpp"
#include "widgets/settingspages/ModerationPage.hpp"
#include "widgets/settingspages/MoltorinoPage.hpp"
#include "widgets/settingspages/NicknamesPage.hpp"
#include "widgets/settingspages/NotificationPage.hpp"
#include "widgets/settingspages/PluginsPage.hpp"
#include "widgets/settingspages/SettingWidget.hpp"
#include "widgets/Window.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>

#include <algorithm>

namespace chatterino {

namespace {

constexpr auto FAVORITE_SETTING_KEY = "muggyFavoriteSettingKey";

class FavoriteSettingsPage final : public SettingsPage
{
public:
    using Open = std::function<bool(const QString &, const QString &)>;

    explicit FavoriteSettingsPage(Open open)
    {
        auto *layout = new QVBoxLayout(this);
        this->hint_ = new QLabel(this);
        this->hint_->setWordWrap(true);
        this->hint_->setTextFormat(Qt::PlainText);
        layout->addWidget(this->hint_);
        this->list_ = new QListWidget(this);
        this->list_->setAccessibleName(QStringLiteral("Favorite settings"));
        this->list_->setMinimumWidth(0);
        this->list_->setTextElideMode(Qt::ElideRight);
        layout->addWidget(this->list_, 1);
        auto *row = new QHBoxLayout;
        this->open_ = new QPushButton(QStringLiteral("Open"), this);
        this->open_->setAccessibleName(QStringLiteral("Open favorite setting"));
        this->remove_ = new QPushButton(QStringLiteral("Remove"), this);
        this->remove_->setAccessibleName(QStringLiteral("Remove favorite setting"));
        row->addWidget(this->open_);
        row->addWidget(this->remove_);
        row->addStretch(1);
        layout->addLayout(row);

        const auto openSelected = [this, open = std::move(open)] {
            if (const auto *item = this->list_->currentItem();
                item && !open(item->data(Qt::UserRole).toString(),
                              item->data(Qt::UserRole + 1).toString()))
            {
                this->hint_->setText(QStringLiteral(
                    "That setting is unavailable. You can remove its favorite."));
            }
        };
        connect(this->open_, &QPushButton::clicked, this, openSelected);
        connect(this->list_, &QListWidget::itemActivated, this, openSelected);
        connect(this->remove_, &QPushButton::clicked, this, [this] {
            const auto *item = this->list_->currentItem();
            if (!item || !getSettings()->isSaveEnabled())
            {
                return;
            }
            auto favorites = getSettings()->favoriteSettings.getValueCopy();
            favorites.erase(item->data(Qt::UserRole).toString().toStdString());
            getSettings()->favoriteSettings.setValue(favorites);
            getSettings()->requestSave();
        });
        connect(this->list_, &QListWidget::currentItemChanged, this, [this] {
            this->updateButtons();
        });
        getSettings()->favoriteSettings.connect(
            [this] { this->reload(); }, this->managedConnections_);
    }

    bool filterElements(const QString &query) override
    {
        this->query_ = query;
        this->reload();
        return query.isEmpty() || this->list_->count() > 0;
    }

private:
    void updateButtons()
    {
        this->open_->setEnabled(this->list_->currentItem() != nullptr);
        this->remove_->setEnabled(this->open_->isEnabled() &&
                                  getSettings()->isSaveEnabled());
    }

    void reload()
    {
        const QSignalBlocker block(this->list_);
        const auto *selected = this->list_->currentItem();
        const auto selectedKey =
            selected ? selected->data(Qt::UserRole).toString() : QString{};
        this->list_->clear();
        for (const auto &[key, favorite] : getSettings()->favoriteSettings.getValue())
        {
            const auto label = QStringLiteral("%1 · %2")
                                   .arg(favorite.title, favorite.section);
            if (!label.contains(this->query_, Qt::CaseInsensitive))
            {
                continue;
            }
            auto *item = new QListWidgetItem(label, this->list_);
            item->setData(Qt::UserRole, QString::fromStdString(key));
            item->setData(Qt::UserRole + 1, favorite.section);
            if (item->data(Qt::UserRole).toString() == selectedKey)
            {
                this->list_->setCurrentItem(item);
            }
        }
        this->list_->sortItems();
        if (!this->list_->currentItem() && this->list_->count() > 0)
        {
            this->list_->setCurrentRow(0);
        }
        this->hint_->setText(QStringLiteral(
            "Right-click a setting in another section and choose Add to Favorites."));
        this->updateButtons();
    }

    QLabel *hint_{};
    QListWidget *list_{};
    QPushButton *open_{};
    QPushButton *remove_{};
    QString query_;
};

class SettingsPageStack : public QStackedWidget
{
public:
    SettingsPageStack()
    {
        QObject::connect(this, &QStackedWidget::currentChanged, this,
                         [this] { this->updateGeometry(); });
    }

    QSize minimumSizeHint() const override
    {
        const auto *page = this->currentWidget();
        return page ? page->minimumSizeHint().expandedTo(page->minimumSize())
                    : QSize();
    }

    QSize sizeHint() const override
    {
        const auto *page = this->currentWidget();
        return page ? page->sizeHint().expandedTo(this->minimumSizeHint())
                    : QSize();
    }
};

void setScrollbarActivity(QScrollBar *bar, bool active)
{
    if (bar->property("recentlyScrolled").toBool() == active)
    {
        return;
    }
    bar->setProperty("recentlyScrolled", active);
    bar->style()->unpolish(bar);
    bar->style()->polish(bar);
    bar->update();
}

void revealScrollbarOnScroll(QScrollBar *bar)
{
    auto *timeout = new QTimer(bar);
    timeout->setSingleShot(true);
    timeout->setInterval(800);
    QObject::connect(bar, &QScrollBar::valueChanged, timeout, [bar, timeout] {
        if (bar->isVisible() && bar->minimum() != bar->maximum())
        {
            setScrollbarActivity(bar, true);
            timeout->start();
        }
    });
    QObject::connect(timeout, &QTimer::timeout, bar, [bar] {
        setScrollbarActivity(bar, false);
    });
}

}

void offerSettingFavorite(QWidget *control, const std::string &key,
                          const QString &title, QWidget *label)
{
    if (!control || key.empty() || title.isEmpty())
    {
        return;
    }
    control->setProperty(FAVORITE_SETTING_KEY, QString::fromStdString(key));
    auto *target = label ? label : control;
    if (target->contextMenuPolicy() != Qt::DefaultContextMenu)
    {
        return;
    }
    target->setContextMenuPolicy(Qt::CustomContextMenu);
    auto tooltip = target->toolTip();
    if (!tooltip.isEmpty())
    {
        tooltip += u'\n';
    }
    target->setToolTip(tooltip + QStringLiteral("Right-click to manage this favorite."));
    QObject::connect(
        target, &QWidget::customContextMenuRequested, target,
        [target, key, title, field = QPointer<QWidget>(control)](QPoint point) {
            if (!getSettings()->isSaveEnabled())
            {
                return;
            }
            auto *parent = target->parentWidget();
            while (parent && !qobject_cast<SettingsPage *>(parent))
            {
                parent = parent->parentWidget();
            }
            auto *page = qobject_cast<SettingsPage *>(parent);
            if (!page || !page->tab())
            {
                return;
            }
            const auto section = page->tab()->name();
            QMenu menu;
            const bool pinned = getSettings()->favoriteSettings.getValue().contains(key);
            auto *toggle = menu.addAction(
                pinned ? QStringLiteral("Remove from Favorites")
                       : QStringLiteral("Add to Favorites"));
            if (menu.exec(target->mapToGlobal(point)) != toggle || !field)
            {
                return;
            }
            auto favorites = getSettings()->favoriteSettings.getValueCopy();
            if (pinned)
            {
                favorites.erase(key);
            }
            else
            {
                favorites.insert_or_assign(key, SettingFavorite{title, section});
            }
            getSettings()->favoriteSettings.setValue(favorites);
            getSettings()->requestSave();
        });
}

SettingsDialog::SettingsDialog(QWidget *parent)
    : BaseWindow(
          {
              BaseWindow::Flags::DisableCustomScaling,
              BaseWindow::Flags::Dialog,
              BaseWindow::DisableLayoutSave,
              BaseWindow::BoundsCheckOnShow,
              BaseWindow::UseSettingsStylesheet,
          },
          parent)
{
    this->setObjectName("SettingsDialog");
    this->setWindowTitle("MuggyRino Settings");
    // Disable the ? button in the titlebar until we decide to use it
    this->setWindowFlags(this->windowFlags() &
                         ~Qt::WindowContextHelpButtonHint);

    this->resize(1000, 640);
    this->themeChangedEvent();

    this->initUi();
    this->addTabs();
    this->updateSettingsGeometry();

    this->addShortcuts();
    this->signalHolder_.managedConnect(getApp()->getHotkeys()->onItemsUpdated,
                                       [this]() {
                                           this->clearShortcuts();
                                           this->addShortcuts();
                                       });
}

void SettingsDialog::addShortcuts()
{
    this->setSearchPlaceholderText();
    HotkeyController::HotkeyMap actions{
        {"search",
         [this](std::vector<QString>) -> QString {
             this->ui_.search->setFocus();
             this->ui_.search->selectAll();
             return "";
         }},
        {"delete", nullptr},
        {"accept", nullptr},
        {"reject", nullptr},
        {"scrollPage", nullptr},
        {"openTab", nullptr},
    };

    this->shortcuts_ = getApp()->getHotkeys()->shortcutsForCategory(
        HotkeyCategory::PopupWindow, actions, this);
}
void SettingsDialog::setSearchPlaceholderText()
{
    QString searchHotkey;
    auto searchSeq = getApp()->getHotkeys()->getDisplaySequence(
        HotkeyCategory::PopupWindow, "search");
    if (!searchSeq.isEmpty())
    {
        searchHotkey =
            "(" + searchSeq.toString(QKeySequence::SequenceFormat::NativeText) +
            ")";
    }
    this->ui_.search->setPlaceholderText("Find in settings... " + searchHotkey);
}

void SettingsDialog::initUi()
{
    auto outerBox = LayoutCreator<QWidget>(this->getLayoutContainer())
                        .setLayoutType<QVBoxLayout>()
                        .withoutSpacing();

    // TOP
    auto header = outerBox.emplace<PageHeader>()
                      .setLayoutType<QHBoxLayout>()
                      .withoutMargin();
    header->setSpacing(10);
    auto edit = header.emplace<QLineEdit>().assign(&this->ui_.search);
    edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    edit->setAccessibleName("Find in settings");
    this->setSearchPlaceholderText();
    edit->setClearButtonEnabled(true);
    this->ui_.search->installEventFilter(this);

    auto textSizeLabel = header.emplace<QLabel>("Settings text");
    auto textSize = header.emplace<QComboBox>().assign(&this->ui_.textSize);
    textSizeLabel->setBuddy(textSize.getElement());
    textSize->setAccessibleName("Settings text size");
    textSize->setToolTip("Changes Settings text size without changing chat text.");
    for (int size = minimumSettingsTextSize; size <= maximumSettingsTextSize; ++size)
    {
        textSize->addItem(QStringLiteral("%1 pt").arg(size), size);
    }
    getSettings()->muggySettingsTextSize.connect(
        [this](int value) {
            const QSignalBlocker blocker(this->ui_.textSize);
            const int size = std::clamp(value, minimumSettingsTextSize,
                                        maximumSettingsTextSize);
            this->ui_.textSize->setCurrentIndex(
                this->ui_.textSize->findData(size));
            this->themeChangedEvent();
            this->updateSettingsGeometry();
        },
        this->signalHolder_);
    QObject::connect(textSize.getElement(), &QComboBox::currentIndexChanged,
                     this, [this] {
                         getSettings()->muggySettingsTextSize =
                             this->ui_.textSize->currentData().toInt();
                     });

    QObject::connect(edit.getElement(), &QLineEdit::textChanged, this,
                     &SettingsDialog::filterElements);

    // CENTER
    auto centerBox =
        outerBox.emplace<QHBoxLayout>().withoutMargin();
    centerBox->setSpacing(12);

    // Keep navigation accessible on short screens and at larger text sizes.
    auto sidebar = centerBox.emplace<QScrollArea>().assign(&this->ui_.tabScroll);
    sidebar->setObjectName("settingsSidebar");
    sidebar->setWidgetResizable(true);
    sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    revealScrollbarOnScroll(sidebar->verticalScrollBar());
    sidebar->setAccessibleName("Settings sections");
    auto navigation = sidebar.emplaceScrollAreaWidget();
    navigation->setObjectName("settingsNavigation");
    navigation
        .setLayoutType<QVBoxLayout>()
        .withoutMargin()
        .assign(&this->ui_.tabContainer);
    this->updateSettingsGeometry();

    // Keep the footer and navigation visible when a page needs more space
    // than the available window.
    auto pages = centerBox.emplace<QScrollArea>().assign(&this->ui_.pageScroll);
    pages->setWidgetResizable(true);
    revealScrollbarOnScroll(pages->verticalScrollBar());
    revealScrollbarOnScroll(pages->horizontalScrollBar());
    this->ui_.pageStack = new SettingsPageStack;
    pages->setWidget(this->ui_.pageStack);
    this->ui_.noSearchResults =
        new QLabel(QStringLiteral("No settings match your search."));
    this->ui_.noSearchResults->setAlignment(Qt::AlignCenter);
    this->ui_.noSearchResults->setWordWrap(true);
    this->ui_.pageStack->addWidget(this->ui_.noSearchResults);

    outerBox->addSpacing(12);

    // BOTTOM
    auto buttons = outerBox.emplace<QDialogButtonBox>(Qt::Horizontal);
    {
        this->ui_.okButton =
            buttons->addButton("Done", QDialogButtonBox::AcceptRole);
        this->ui_.okButton->setObjectName("settingsDone");
        this->ui_.cancelButton =
            buttons->addButton("Cancel", QDialogButtonBox::RejectRole);
        this->ui_.cancelButton->setToolTip(
            "Discard pending settings. Theme changes are saved as you edit.");
    }

    // ---- misc
    this->ui_.pageStack->setObjectName("pages");

    QObject::connect(this->ui_.okButton, &QPushButton::clicked, this,
                     &SettingsDialog::onOkClicked);
    QObject::connect(this->ui_.cancelButton, &QPushButton::clicked, this,
                     &SettingsDialog::onCancelClicked);
}

void SettingsDialog::filterElements(const QString &text)
{
    SettingsDialogTab *firstMatch = nullptr;
    for (auto &&tab : this->tabs_)
    {
        const bool matches = tab->page()->filterElements(text) ||
                             tab->name().contains(text, Qt::CaseInsensitive);
        tab->setVisible(matches);
        if (matches && !firstMatch)
        {
            firstMatch = tab;
        }
    }

    if (!firstMatch)
    {
        this->ui_.pageStack->setCurrentWidget(this->ui_.noSearchResults);
        this->ui_.pageScroll->verticalScrollBar()->setValue(0);
        this->ui_.pageScroll->horizontalScrollBar()->setValue(0);
    }
    else if (this->lastSelectedByUser_ && !this->lastSelectedByUser_->isHidden())
    {
        this->selectTab(this->lastSelectedByUser_, false);
    }
    else
    {
        this->selectTab(this->selectedTab_ && !this->selectedTab_->isHidden()
                            ? this->selectedTab_
                            : firstMatch,
                        false);
    }

    // remove duplicate spaces
    bool shouldShowSpace = false;

    for (int i = 0; i < this->ui_.tabContainer->count(); i++)
    {
        auto *item = this->ui_.tabContainer->itemAt(i);
        if (auto *x = dynamic_cast<QSpacerItem *>(item); x)
        {
            x->changeSize(10, shouldShowSpace ? 8 : 0);
            shouldShowSpace = false;
        }
        else if (item->widget())
        {
            shouldShowSpace |= item->widget()->isVisible();
        }
    }
    this->ui_.tabContainer->invalidate();
}

void SettingsDialog::setElementFilter(const QString &query)
{
    this->ui_.search->setText(query);
}

void SettingsDialog::showCustomizationPage()
{
    this->setElementFilter({});
    this->selectTab(SettingsTabId::Customization);
}

bool SettingsDialog::eventFilter(QObject *object, QEvent *event)
{
    if (object == this->ui_.search && event->type() == QEvent::KeyPress)
    {
        auto *keyEvent = dynamic_cast<QKeyEvent *>(event);
        if (keyEvent == QKeySequence::DeleteStartOfWord &&
            this->ui_.search->selectionLength() > 0)
        {
            this->ui_.search->backspace();
            return true;
        }
    }
    return false;
}

void SettingsDialog::addTabs()
{
    this->ui_.tabContainer->setSpacing(2);
    this->ui_.tabContainer->setContentsMargins(5, 8, 5, 8);

    // Constructors are wrapped in std::function to remove some strain from first time loading.

    // clang-format off
    this->addTab([]{return new GeneralPage;},          "General",        ":/settings/about.svg", SettingsTabId::General);
    this->addTab([]{return new CustomizationPage;},    "Customization",  ":/settings/customization.svg", SettingsTabId::Customization);
    this->addTab([this]{
        return new FavoriteSettingsPage([this](const QString &key, const QString &section) {
            return this->openFavorite(key, section);
        });
    }, "Favorites", ":/settings/highlights.svg", SettingsTabId::Favorites);
    this->addTab([]{return new MoltorinoPage;},        "MuggyRino",      ":/icon.png",          SettingsTabId::Moltorino);
    this->ui_.tabContainer->addSpacing(8);
    this->addTab([]{return new AccountsPage;},         "Accounts",       ":/settings/accounts.svg", SettingsTabId::Accounts);
    this->addTab([]{return new NicknamesPage;},        "Nicknames",      ":/settings/nicknames.svg");
    this->ui_.tabContainer->addSpacing(8);
    this->addTab([]{return new CommandPage;},          "Commands",       ":/settings/commands.svg");
    this->addTab([]{return new HighlightingPage;},     "Highlights",     ":/settings/highlights.svg", SettingsTabId::Highlights);
    this->addTab([]{return new IgnoresPage;},          "Ignores",        ":/settings/ignores.svg");
    this->addTab([]{return new FiltersPage;},          "Filters",        ":/settings/filters.svg");
    this->ui_.tabContainer->addSpacing(8);
    this->addTab([]{return new KeyboardSettingsPage;}, "Hotkeys",        ":/settings/hotkeys.svg");
    this->addTab([]{return new ModerationPage;},       "Moderation",     ":/settings/moderation.svg", SettingsTabId::Moderation);
    this->addTab([]{return new NotificationPage;},     "Live Notifications",  ":/settings/live-notifications.svg");
    this->addTab([]{return new ExternalToolsPage;},    "External tools", ":/settings/external-tools.svg");
#ifdef CHATTERINO_HAVE_PLUGINS
    this->addTab([]{return new PluginsPage;},          "Plugins",        ":/settings/plugins.svg", SettingsTabId::Plugins);
#endif
    this->ui_.tabContainer->addStretch(1);
    this->addTab([]{return new BackupSharingPage;},    "Settings Manager", ":/settings/settings-manager.svg", SettingsTabId::SettingsManager, Qt::AlignBottom);
    this->addTab([]{return new AboutPage;},            "About",          ":/settings/about.svg", SettingsTabId::About, Qt::AlignBottom);
    // clang-format on
}

void SettingsDialog::addTab(std::function<SettingsPage *()> page,
                            const QString &name, const QString &iconPath,
                            SettingsTabId id, Qt::Alignment alignment)
{
    auto *tab = new SettingsDialogTab(this, std::move(page), name, iconPath, id);

    this->ui_.tabContainer->addWidget(tab, 0, alignment);
    this->tabs_.push_back(tab);

    if (this->tabs_.size() == 1)
    {
        this->selectTab(tab);
    }
}

void SettingsDialog::selectTab(SettingsDialogTab *tab, bool byUser)
{
    const bool changed = this->selectedTab_ != tab;
    this->selectedTab_ = tab;
    if (byUser)
    {
        this->lastSelectedByUser_ = tab;
    }

    // Programmatic selection (including filtering) must not re-enter via
    // the button's toggled signal. Exclusive navigation handles the old row.
    const QSignalBlocker blockNavigation(tab);
    tab->setSelected(true);

    auto *page = tab->page();
    if (this->ui_.pageStack->indexOf(page) == -1)
    {
        this->ui_.pageStack->addWidget(page);
        for (auto *bar : page->findChildren<QScrollBar *>())
        {
            revealScrollbarOnScroll(bar);
        }
    }
    this->ui_.pageStack->setCurrentWidget(page);
    if (changed)
    {
        this->ui_.pageScroll->verticalScrollBar()->setValue(0);
        this->ui_.pageScroll->horizontalScrollBar()->setValue(0);
    }
    this->ui_.tabScroll->ensureWidgetVisible(tab, 0, 4);
}

void SettingsDialog::selectTab(SettingsTabId id)
{
    auto *t = this->tab(id);
    assert(t);
    if (!t)
    {
        return;
    }

    this->selectTab(t);
}

bool SettingsDialog::openFavorite(const QString &key, const QString &section)
{
    const auto tab = std::ranges::find_if(this->tabs_, [&](const auto *item) {
        return item->name() == section;
    });
    if (tab == this->tabs_.end())
    {
        return false;
    }
    const auto widgets = (*tab)->page()->findChildren<QWidget *>();
    const auto found = std::ranges::find_if(widgets, [&](auto *widget) {
        return widget->property(FAVORITE_SETTING_KEY).toString() == key;
    });
    if (found == widgets.end())
    {
        return false;
    }

    this->setElementFilter({});
    this->selectTab(*tab);
    for (auto *child = *found; child != this && child->parentWidget();
         child = child->parentWidget())
    {
        if (auto *view = qobject_cast<GeneralPageView *>(child))
        {
            view->expandAdvancedGroupFor(*found);
        }
        if (auto *stack = qobject_cast<QStackedWidget *>(child->parentWidget());
            stack && stack->indexOf(child) >= 0)
        {
            stack->setCurrentWidget(child);
        }
    }
    QTimer::singleShot(0, this, [field = QPointer<QWidget>(*found)] {
        if (!field || !field->isVisible())
        {
            return;
        }
        for (auto *parent = field->parentWidget(); parent;
             parent = parent->parentWidget())
        {
            if (auto *scroll = qobject_cast<QScrollArea *>(parent))
            {
                scroll->ensureWidgetVisible(field, 12, 12);
            }
        }
        field->setFocus(Qt::OtherFocusReason);
    });
    return true;
}

SettingsDialogTab *SettingsDialog::tab(SettingsTabId id)
{
    for (auto &&tab : this->tabs_)
    {
        if (tab->id() == id)
        {
            return tab;
        }
    }

    assert(false);
    return nullptr;
}

void SettingsDialog::showDialog(SettingsDialogPreference preferredTab,
                               const HighlightMatch *recordedRule)
{
    static QPointer<SettingsDialog> instance;
    const bool opening = !instance || !instance->isVisible();
    if (instance == nullptr)
    {
        instance = new SettingsDialog(&getApp()->getWindows()->getMainWindow());
    }
    else
    {
        instance->refresh();
    }

    // Keep pending edits cancelable when a shortcut navigates an open window.
    if (opening)
    {
        getSettings()->saveSnapshot();
    }

    switch (preferredTab)
    {
        case SettingsDialogPreference::Plugins:
#ifdef CHATTERINO_HAVE_PLUGINS
            instance->selectTab(SettingsTabId::Plugins);
#endif
            break;

        case SettingsDialogPreference::Favorites:
            instance->selectTab(SettingsTabId::Favorites);
            break;

        case SettingsDialogPreference::Accounts:
            instance->setElementFilter({});
            instance->selectTab(SettingsTabId::Accounts);
            break;

        case SettingsDialogPreference::Highlights:
            if (auto *tab = instance->tab(SettingsTabId::Highlights))
            {
                instance->selectTab(tab);
                if (recordedRule != nullptr)
                {
                    if (auto *page = dynamic_cast<HighlightingPage *>(tab->page()))
                    {
                        page->selectRecordedRule(*recordedRule);
                    }
                }
            }
            break;

        case SettingsDialogPreference::ModerationActions:
            if (auto *tab = instance->tab(SettingsTabId::Moderation))
            {
                instance->selectTab(tab);
                if (auto *page = dynamic_cast<ModerationPage *>(tab->page()))
                {
                    page->selectModerationActions();
                }
            }
            break;

        case SettingsDialogPreference::StreamerMode: {
            instance->selectTab(SettingsTabId::General);
        }
        break;

        case SettingsDialogPreference::About: {
            instance->selectTab(SettingsTabId::About);
        }
        break;

        case SettingsDialogPreference::CustomizationImport:
            instance->showCustomizationPage();
            if (auto *tab = instance->tab(SettingsTabId::Customization))
            {
                if (auto *page = dynamic_cast<CustomizationPage *>(tab->page()))
                {
                    page->showImport();
                }
            }
            break;

        case SettingsDialogPreference::VisibleBadges:
            instance->selectTab(SettingsTabId::General);
            break;

        case SettingsDialogPreference::Moltorino: {
            instance->selectTab(SettingsTabId::Moltorino);
        }
        break;

        case SettingsDialogPreference::MoltorinoAccounts: {
            if (auto *tab = instance->tab(SettingsTabId::Moltorino))
            {
                instance->selectTab(tab);
                if (auto *page = dynamic_cast<MoltorinoPage *>(tab->page()))
                {
                    page->showAccountSetup();
                }
            }
        }
        break;

        case SettingsDialogPreference::BotBadge: {
            if (auto *tab = instance->tab(SettingsTabId::Moltorino))
            {
                instance->selectTab(tab);
                if (auto *page = dynamic_cast<MoltorinoPage *>(tab->page()))
                {
                    page->showBotBadgeSetup();
                }
            }
        }
        break;

        default:;
    }

    if (instance->isMinimized())
    {
        instance->setWindowState((instance->windowState() &
                                  ~Qt::WindowMinimized) |
                                 Qt::WindowActive);
    }
    if (instance->width() < 200 || instance->height() < 120)
    {
        instance->resize(1000, 640);
    }
    instance->show();
    if (preferredTab == SettingsDialogPreference::StreamerMode)
    {
        // this is needed because each time the settings are opened, the query is reset
        instance->setElementFilter("Streamer Mode");
    }
    else if (preferredTab == SettingsDialogPreference::VisibleBadges)
    {
        if (auto *tab = instance->tab(SettingsTabId::General))
        {
            if (auto *page = dynamic_cast<GeneralPage *>(tab->page()))
            {
                QTimer::singleShot(0, page, [page] { page->showBadgeSources(); });
            }
        }
    }
    instance->activateWindow();
    instance->raise();
    instance->setFocus();
}

void SettingsDialog::refresh()
{
    // Update tabs that have already been opened. Calling page() here would
    // construct every settings page on repeated opens, which is rough during
    // startup and defeats the lazy loading above.
    for (auto *tab : this->tabs_)
    {
        if (auto *page = tab->createdPage())
        {
            page->onShow();
        }
    }
}

void SettingsDialog::updateSettingsGeometry()
{
    const QFontMetrics type(this->font());
    int width = 168;
    for (SettingsDialogTab *tab : this->tabs_)
    {
        tab->setMinimumHeight(std::max(34, type.height() + 12));
        width = std::max(width, type.horizontalAdvance(tab->name()) + 68);
    }

    if (this->ui_.tabScroll)
    {
        this->ui_.tabScroll->setFixedWidth(width);
    }
}

void SettingsDialog::showEvent(QShowEvent *e)
{
    this->ui_.search->setText("");
    BaseWindow::showEvent(e);
}

///// Widget creation helpers
void SettingsDialog::onOkClicked()
{
    this->flushThemeEdits();
    if (!getApp()->getArgs().dontSaveSettings)
    {
        getApp()->getCommands()->save();
    }

    getSettings()->requestSave();

    this->close();
}

void SettingsDialog::onCancelClicked()
{
    this->flushThemeEdits();
    const QString activeTheme = getTheme()->themeName.getValue();
    getSettings()->restoreSnapshot();
    getTheme()->selectTheme(activeTheme);
    getSettings()->requestSave();

    this->close();
}

void SettingsDialog::flushThemeEdits()
{
    auto *customization = this->tab(SettingsTabId::Customization);
    if (auto *page =
            static_cast<CustomizationPage *>(customization->createdPage()))
    {
        page->flushThemeEdits();
    }
}

}  // namespace chatterino
