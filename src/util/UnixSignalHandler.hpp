// SPDX-FileCopyrightText: 2025 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QtGlobal>

// Qt 6.9's moc can miss Q_OS_UNIX when preprocessing Apple SDK headers.
#if defined(Q_OS_UNIX) || \
    (defined(Q_MOC_RUN) && (defined(__APPLE__) || defined(__unix__)))
#    include <QObject>
#    include <QSocketNotifier>

#    include <array>

namespace chatterino {

class UnixSignalHandler : public QObject
{
    Q_OBJECT

public:
    UnixSignalHandler(int signal);

    static void fired(int signal);

Q_SIGNALS:
    void signalFired();

private:
    void handleSignal();

    std::array<int, 2> fd{};
    QSocketNotifier *socketNotifier;
};

}

#endif
