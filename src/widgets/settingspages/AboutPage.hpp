// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/settingspages/SettingsPage.hpp"

class QLabel;
class QFormLayout;

namespace chatterino {

class AboutPage : public SettingsPage
{
public:
    AboutPage();
    bool filterElements(const QString &query) override;

private:
    void addLicense(QFormLayout *form, const QString &name_,
                    const QString &website, const QString &licenseLink);

    void populateCredits(QWidget *container);
};

}
