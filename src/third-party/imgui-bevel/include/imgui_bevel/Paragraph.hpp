// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>

namespace bevel
{

// Text that may have several lines, as one item in the current font and colour. Its lines are
// GetStyle().fonts.lineHeight apart, for which ImGui's own text has no setting. A line ends at a line break, and where
// the next word would pass the width, in px on screen; 0 for line breaks only. A word that is longer than a line breaks
// after its last underscore that fits, or anywhere if it has none.
void Paragraph(const char* text, float width = 0.0f);
[[nodiscard]] ImVec2 ParagraphSize(const char* text, float width = 0.0f);

// A tooltip with such a text, in place of one that was set before in this frame. Unlike ImGui::SetTooltip(), it has the
// small text size wherever it is called, not the font of the control that it explains.
void Tooltip(const char* text, float width = 0.0f);

} // namespace bevel
