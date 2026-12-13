// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/EtchedPanel.hpp"
#include "imgui_bevel/Bevel.hpp"
#include <imgui_internal.h>

namespace bevel
{

EtchedPanel::EtchedPanel(const char* id, ImVec2 size)
{
	// No ImGui border, which would be flat; the padding a bordered child gets is kept, so the content sits where it
	// did
	ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding);

	// The groove lies on the child's edges and one edge outside them, beyond the clip rect its content gets
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	window->DrawList->PushClipRectFullScreen();
	Bevel::DrawEtchedFrame(window->DrawList, window->Rect());
	window->DrawList->PopClipRect();
}

EtchedPanel::~EtchedPanel() { ImGui::EndChild(); }

} // namespace bevel
