// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Splitter.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>
#include <imgui_internal.h>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kThickness = 8.0f;
constexpr float kGripLength = 34.0f;

} // namespace

float Splitter::Thickness() { return std::round(kThickness * DpiScale()); }

bool Splitter::Render(float& size, float minSize, float maxSize, float defaultSize, float length)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	bool isVertical = _axis == SplitAxis::Vertical;
	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect gap(origin, origin + (isVertical ? ImVec2(Thickness(), length) : ImVec2(length, Thickness())));
	ImGuiID id = ImGui::GetID(_id.c_str());
	ImGui::ItemSize(gap);
	if (!ImGui::ItemAdd(gap, id))
		return false;

	bool hovered = false;
	bool held = false;
	ImGui::ButtonBehavior(gap, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
	if (hovered || held)
		ImGui::SetMouseCursor(isVertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);

	float mouse = isVertical ? ImGui::GetIO().MousePos.x : ImGui::GetIO().MousePos.y;
	if (ImGui::IsItemActivated())
		_grabOffset = size - mouse;
	float wanted = size;
	if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
	{
		wanted = defaultSize;
		// The button is still down. Without this, the drag would take the boundary back to the mouse.
		_grabOffset = wanted - mouse;
	}
	else if (held)
		wanted = std::round(mouse + _grabOffset);
	// Only what the user does is limited here: a size from elsewhere is the caller's business
	bool changed = false;
	if (wanted != size)
	{
		wanted = std::clamp(wanted, minSize, std::max(minSize, maxSize));
		changed = wanted != size;
		size = wanted;
	}
	if (changed)
		ImGui::MarkItemEdited(id);

	// The same etch as a frame's: a dark line, and a light one beside it
	const Palette& colors = GetStyle().colors;
	float edge = Bevel::EdgeWidth();
	float halfGrip = std::round(kGripLength * DpiScale() * 0.5f);
	ImVec2 centre = ImFloor(gap.GetCenter());
	ImU32 dark = hovered || held ? colors.accentText : colors.outline;
	ImVec2 along = isVertical ? ImVec2(0.0f, halfGrip) : ImVec2(halfGrip, 0.0f);
	ImVec2 across = isVertical ? ImVec2(edge, 0.0f) : ImVec2(0.0f, edge);
	window->DrawList->AddRectFilled(centre - along - across, centre + along, dark);
	window->DrawList->AddRectFilled(centre - along, centre + along + across, colors.etchHighlight);
	return changed;
}

} // namespace bevel
