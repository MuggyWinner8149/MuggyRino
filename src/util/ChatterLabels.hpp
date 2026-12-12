// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "util/Expected.hpp"

#include <pajlada/signals/signal.hpp>
#include <QHash>
#include <QString>

namespace chatterino {

struct ChatterLabel {
    QString platform;
    QString author;
    QString name;
};

using ChatterLabels = QHash<QString, ChatterLabel>;

ExpectedStr<ChatterLabels> loadChatterLabels(const QString &directory);
ExpectedStr<void> setChatterLabel(const QString &directory, ChatterLabel label);
QString chatterLabelFor(const ChatterLabels &labels, const QString &platform,
                       const QString &author);
pajlada::Signals::Signal<const QString &> &chatterLabelsChanged();

}  // namespace chatterino
