// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QGroupBox>
#include <QPointer>

class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;

namespace chatterino {

class BackendBindings final : public QGroupBox
{
public:
    explicit BackendBindings(const QString &profileDirectory,
                             QWidget *parent = nullptr);

    static bool hasSavedBindingForChannel(const QString &profileDirectory,
                                          const QString &channel);
    static void showSavedBindingForChannel(const QString &profileDirectory,
                                           const QString &channel,
                                           QWidget *parent);

private:
    void load();
    void save();
    void forget();
    void probe();
    void clearPreview();

    const QString configPath_;
    QLineEdit *endpoint_{};
    QLineEdit *field_{};
    QLineEdit *channel_{};
    QLabel *status_{};
    QLabel *preview_{};
    QPushButton *test_{};
    QPushButton *remove_{};
    QNetworkAccessManager *network_{};
    QPointer<QNetworkReply> reply_;
};

}  // namespace chatterino
