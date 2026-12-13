// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once

namespace bevel
{

// Declared only when the library is built with IMGUI_BEVEL_FONTS (the default)
#ifdef IMGUI_BEVEL_DEFAULT_FONTS

// Adds the bundled JetBrains Mono Regular, SemiBold and Italic to ImGui's font atlas and sets them in
// GetStyle().fonts, which gives the controls their designed look and the app an italic of the same family. Call it
// once, right after ImGui::CreateContext(). Regular goes in first, so it becomes ImGui's default font if the app has
// added none before.
void LoadDefaultFonts();

#endif

} // namespace bevel
