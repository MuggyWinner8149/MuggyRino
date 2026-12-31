// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

namespace chatterino {

class Split;
class Window;

namespace askmuggy {
struct Recipe;
}

void showAskMuggy(Window *window, Split *split);
void showAskMuggyRecipe(Window *window, Split *split,
                        const askmuggy::Recipe &recipe);
QString previewAskMuggyRecipe(Window *window, const QString &name);

}  // namespace chatterino
