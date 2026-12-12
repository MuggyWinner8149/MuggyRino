// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/SettingsDialogTab.hpp"

#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/settingspages/SettingsPage.hpp"

#include <QIcon>

namespace chatterino {

SettingsDialogTab::SettingsDialogTab(SettingsDialog *dialog,
                                     std::function<SettingsPage *()> lazyPage,
                                     const QString &name,
                                     const QString &imageFileName,
                                     SettingsTabId id)
    : QPushButton(QIcon(imageFileName), name, dialog)
    , lazyPage_(std::move(lazyPage))
    , id_(id)
    , name_(name)
{
    this->setObjectName("settingsNavigationTab");
    this->setIconSize(QSize(20, 20));
    this->setCheckable(true);
    this->setAutoExclusive(true);
    this->setAutoDefault(false);
    this->setFocusPolicy(Qt::StrongFocus);
    this->setCursor(QCursor(Qt::PointingHandCursor));
    this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QObject::connect(this, &QPushButton::toggled, dialog,
                     [this, dialog](bool checked) {
        if (checked)
        {
            dialog->selectTab(this);
        }
    });
}

void SettingsDialogTab::setSelected(bool selected)
{
    this->setChecked(selected);
}

SettingsPage *SettingsDialogTab::page()
{
    if (this->page_)
    {
        return this->page_;
    }

    this->page_ = this->lazyPage_();
    this->page_->setTab(this);
    return this->page_;
}

SettingsPage *SettingsDialogTab::createdPage() const
{
    return this->page_;
}

const QString &SettingsDialogTab::name() const
{
    return this->name_;
}

SettingsTabId SettingsDialogTab::id() const
{
    return this->id_;
}

}  // namespace chatterino
