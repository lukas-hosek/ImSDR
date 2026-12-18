// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>

namespace bevel::detail
{

// Makes the sizes of a font count its em square, see AddEmbeddedFont. The config must hold a TrueType file already.
void UseEmSquare(ImFontConfig& config);

} // namespace bevel::detail
