// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/AskMuggy.hpp"

#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>

#include <functional>

class QNetworkReply;

namespace chatterino::askmuggy {

class Client : public QObject
{
public:
    using Callback = std::function<void(ExpectedStr<QByteArray>)>;

    explicit Client(QObject *parent = nullptr);
    ~Client() override;

    bool busy() const;
    void start(Request request, Callback callback);
    void cancel();

private:
    void readAvailable();
    void finish(ExpectedStr<QByteArray> result);

    QNetworkAccessManager network_;
    QTimer deadline_;
    QPointer<QNetworkReply> reply_;
    QByteArray received_;
    Callback callback_;
    bool modelCatalog_ = false;
};

}  // namespace chatterino::askmuggy
