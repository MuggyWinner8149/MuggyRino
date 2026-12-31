// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/AskMuggy.hpp"

#include <QLocalServer>

#include <functional>

namespace chatterino::askmuggy {

class McpConnection : public QObject
{
public:
    using Preview = std::function<ExpectedStr<void>(Plan)>;

    explicit McpConnection(QObject *parent = nullptr);
    ExpectedStr<QString> start(Preview preview);
    void stop();
    bool enabled() const;

private:
    QLocalServer server_;
    Preview preview_;
};

bool validMcpSession(const QString &name);
int runMcpConnection(const QString &name);

}  // namespace chatterino::askmuggy
