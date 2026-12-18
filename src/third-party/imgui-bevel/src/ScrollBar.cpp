// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/ScrollBar.hpp"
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
constexpr float kThickness = 12.0f;
// Between the trough and the thumb, as around a key in a trough
constexpr float kThumbInset = 2.0f;
constexpr float kThumbMinLength = 20.0f;

float Scaled(float px) { return std::round(px * DpiScale()); }

} // namespace

float ScrollBar::Thickness() { return Scaled(kThickness); }

bool ScrollBar::Render(double& position, double visible, double total, float length)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	const ImGuiAxis axis = _axis == ScrollAxis::Vertical ? ImGuiAxis_Y : ImGuiAxis_X;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImRect trough(
		origin, origin + (axis == ImGuiAxis_Y ? ImVec2(Thickness(), length) : ImVec2(length, Thickness())));
	const ImGuiID id = ImGui::GetID(_id.c_str());
	ImGui::ItemSize(trough);
	if (!ImGui::ItemAdd(trough, id))
		return false;

	ImRect track = trough;
	track.Expand(-Scaled(kThumbInset));
	const float trackStart = track.Min[axis];
	const float trackLength = std::max(track.Max[axis] - trackStart, 0.0f);
	const double visibleShare = total > 0.0 ? std::clamp(visible / total, 0.0, 1.0) : 1.0;
	const float thumbLength = std::min(
		std::max(trackLength * static_cast<float>(visibleShare), Scaled(kThumbMinLength)), trackLength);
	// The thumb's way stands for that of the position. It is shorter than the rest of the track where the thumb is
	// longer than its share.
	const float travel = trackLength - thumbLength;
	const double maxPosition = total - visible;
	const bool canMove = travel > 0.0f && maxPosition > 0.0;
	const auto thumbStart = [&]
	{
		const double moved = canMove ? std::clamp(position / maxPosition, 0.0, 1.0) : 0.0;
		return trackStart + travel * static_cast<float>(moved);
	};

	bool hovered = false;
	bool held = false;
	const bool pressed = ImGui::ButtonBehavior(trough, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
	const float mouse = ImGui::GetIO().MousePos[axis];
	const auto isOnThumb = [&] { return mouse >= thumbStart() && mouse < thumbStart() + thumbLength; };
	const bool isBesideThumb = pressed && !isOnThumb();
	if (pressed)
		_grabOffset = isBesideThumb ? thumbLength * 0.5f : mouse - thumbStart();
	bool changed = false;
	// A thumb that is only held stays exactly where it is, as its place in px is less exact than the position
	if (held && canMove && (isBesideThumb || ImGui::GetIO().MouseDelta[axis] != 0.0f))
	{
		const float moved = std::clamp((mouse - _grabOffset - trackStart) / travel, 0.0f, 1.0f);
		const double wanted = static_cast<double>(moved) * maxPosition;
		changed = wanted != position;
		position = wanted;
	}
	if (changed)
		ImGui::MarkItemEdited(id);

	Bevel::DrawWell(window->DrawList, trough, WellKind::Trough);
	ImRect thumb = track;
	thumb.Min[axis] = thumbStart();
	thumb.Max[axis] = thumb.Min[axis] + thumbLength;
	const bool isLit = canMove && (held || (hovered && isOnThumb()));
	Bevel::DrawKey(window->DrawList, thumb, Bevel::LookOf(false, isLit, false, false), false);
	return changed;
}

} // namespace bevel
