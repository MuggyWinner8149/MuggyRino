// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/BaseWindow.hpp"

#include <pajlada/settings/setting.hpp>
#include <QFrame>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QScrollArea;
class QStackedWidget;

namespace chatterino {

class SettingsPage;
class SettingsDialogTab;
class ModerationPage;
enum class SettingsTabId;

class PageHeader : public QFrame
{
    Q_OBJECT
};

enum class SettingsDialogPreference {
    NoPreference,
    StreamerMode,
    Accounts,
    ModerationActions,
    About,
    CustomizationImport,
    VisibleBadges,
    Moltorino,
    Highlights,
    MoltorinoAccounts,
    BotBadge,
    Favorites,
    Plugins,
};

struct HighlightMatch;

class SettingsDialog : public BaseWindow
{
    SettingsDialog(QWidget *parent);

public:
    static void showDialog(SettingsDialogPreference preferredTab =
                               SettingsDialogPreference::NoPreference,
                           const HighlightMatch *recordedRule = nullptr);
    void showCustomizationPage();

protected:
    void showEvent(QShowEvent *) override;

private:
    void refresh();

    void initUi();
    void updateSettingsGeometry();
    SettingsDialogTab *tab(SettingsTabId id);
    void addTabs();
    void addTab(std::function<SettingsPage *()> page, const QString &name,
                const QString &iconPath, SettingsTabId id = {},
                Qt::Alignment alignment = Qt::AlignTop);
    void selectTab(SettingsDialogTab *tab, const bool byUser = true);
    void selectTab(SettingsTabId id);
    bool openFavorite(const QString &key, const QString &section);
    void filterElements(const QString &query);
    void setElementFilter(const QString &query);
    bool eventFilter(QObject *object, QEvent *event) override;

    void onOkClicked();
    void onCancelClicked();
    void flushThemeEdits();
    void addShortcuts() override;
    void setSearchPlaceholderText();

    struct {
        QScrollArea *tabScroll{};
        QVBoxLayout *tabContainer{};
        QScrollArea *pageScroll{};
        QStackedWidget *pageStack{};
        QLabel *noSearchResults{};
        QPushButton *okButton{};
        QPushButton *cancelButton{};
        QLineEdit *search{};
        QComboBox *textSize{};
    } ui_;
    std::vector<SettingsDialogTab *> tabs_;
    SettingsDialogTab *selectedTab_{};
    SettingsDialogTab *lastSelectedByUser_{};
    friend class SettingsDialogTab;
};

}
