// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/ChatAppearance.hpp"
#include "common/WindowDescriptors.hpp"

#include <QPointer>

#include <optional>

namespace chatterino {

class SplitContainer;

class ClosedSplits
{
public:
    struct SplitInfo {
        SplitDescriptor descriptor;
        ChatAppearance appearance;
        QPointer<SplitContainer> tab;
    };

    static void push(SplitInfo split);
    static std::optional<SplitInfo> pop();
    static bool empty();
};

}
