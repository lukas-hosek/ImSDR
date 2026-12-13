// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/DefaultFonts.hpp"
#include "imgui_bevel/Style.hpp"
#include "imgui_bevel/detail/EmbeddedFonts.hpp"

namespace bevel
{

void LoadDefaultFonts()
{
	Fonts& fonts = GetStyle().fonts;
	// Regular is added first, which makes it ImGui's default font when the atlas was empty.
	fonts.regular = AddEmbeddedFont(detail::JetBrainsMonoRegularTtf());
	fonts.semiBold = AddEmbeddedFont(detail::JetBrainsMonoSemiBoldTtf());
	fonts.italic = AddEmbeddedFont(detail::JetBrainsMonoItalicTtf());
}

} // namespace bevel
