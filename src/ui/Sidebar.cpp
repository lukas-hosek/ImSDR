// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/Sidebar.hpp"

#include <cmath>
#include <imgui_bevel/Style.hpp>

namespace ui
{

constexpr float kWidth = 330.0f; // at 1x scale

float Sidebar::Width() { return std::round(kWidth * bevel::DpiScale()); }

void Sidebar::FollowSource()
{
	modules::IIqSource& source = _receiver.Source();
	if (_sourceWindow && _sourceWindow->BelongsTo(source))
		return;
	_sourceWindow.reset();
	if (std::unique_ptr<modules::IModulePanel> panel = _panels.Create(source))
		_sourceWindow.emplace(source, std::move(panel));
}

void Sidebar::Render(float height, const ImRect& popoverArea)
{
	FollowSource();
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32_BLACK_TRANS);
	const bool isVisible = ImGui::BeginChild("sidebar", ImVec2(Width(), height));
	ImGui::PopStyleColor();
	if (isVisible && _sourceWindow)
		_sourceWindow->Render(popoverArea);
	ImGui::EndChild();
}

} // namespace ui
