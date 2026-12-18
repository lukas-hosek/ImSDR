// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/GreyedOut.hpp"

#include "imgui_bevel/Style.hpp"

#include <cmath>

namespace bevel
{

GreyedOut::GreyedOut(bool isGreyedOut)
{
	if (!isGreyedOut)
		return;
	// Only for the mouse: the text of ImGui's own widgets would fade twice
	ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
	ImGui::BeginDisabled();
	_drawList = ImGui::GetWindowDrawList();
	_firstVertex = _drawList->VtxBuffer.Size;
}

// The controls paint with the colours of the palette, at whatever alpha those have. Fading what they have painted is
// the same for all of them.
GreyedOut::~GreyedOut()
{
	if (_drawList == nullptr)
		return;
	for (int index = _firstVertex; index < _drawList->VtxBuffer.Size; ++index)
	{
		ImU32& color = _drawList->VtxBuffer[index].col;
		float alpha = static_cast<float>((color & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT);
		color =
			(color & ~IM_COL32_A_MASK) | static_cast<ImU32>(std::lround(alpha * kGreyedOutAlpha)) << IM_COL32_A_SHIFT;
	}
	ImGui::EndDisabled();
	ImGui::PopStyleVar();
}

} // namespace bevel
