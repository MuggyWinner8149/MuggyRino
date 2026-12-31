// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/AskMuggyClient.hpp"

#include <QTcpServer>

#include <memory>

class QLockFile;

namespace chatterino::askmuggy {

class ChatGPTAccount : public QObject
{
public:
    using Callback = std::function<void(ExpectedStr<QString>)>;

    explicit ChatGPTAccount(QString profile, QObject *parent = nullptr);
    ~ChatGPTAccount() override;

    bool busy() const;
    void signIn(Callback callback);
    void accessToken(Callback callback);
    void forget(Callback callback);
    void cancel();

private:
    bool begin(Callback callback);
    void finish(ExpectedStr<QString> outcome);
    void startBrowser(const QJsonObject &saved);
    void exchangeCode(const QString &code, const QString &clientId);
    void refresh(QJsonObject saved);
    void save(QJsonObject record);

    QString profile_;
    QString slot_;
    Client client_;
    QTcpServer listener_;
    QTimer loginDeadline_;
    Callback callback_;
    std::shared_ptr<QLockFile> lock_;
    quint64 generation_ = 0;
    QString state_;
    QString nonce_;
    QString verifier_;
    QString redirect_;
    QString expectedClient_;
    QString expectedSubject_;
};

}  // namespace chatterino::askmuggy
