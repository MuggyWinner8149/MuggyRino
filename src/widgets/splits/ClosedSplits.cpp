// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/splits/ClosedSplits.hpp"

#include "debug/AssertInGuiThread.hpp"

#include <deque>
#include <utility>

namespace chatterino {
namespace {

constexpr size_t MAX_CLOSED_SPLITS = 20;
std::deque<ClosedSplits::SplitInfo> closedSplits;

}  // namespace

void ClosedSplits::push(SplitInfo split)
{
    assertInGuiThread();
    if (closedSplits.size() == MAX_CLOSED_SPLITS)
    {
        closedSplits.pop_front();
    }
    closedSplits.push_back(std::move(split));
}

std::optional<ClosedSplits::SplitInfo> ClosedSplits::pop()
{
    assertInGuiThread();
    if (closedSplits.empty())
    {
        return std::nullopt;
    }
    auto split = std::move(closedSplits.back());
    closedSplits.pop_back();
    return split;
}

bool ClosedSplits::empty()
{
    assertInGuiThread();
    return closedSplits.empty();
}

}
