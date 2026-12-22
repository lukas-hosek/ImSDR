// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "Padlock.hpp"
#include <cmath>
#include <imgui_internal.h>

namespace bevel::detail
{

namespace
{

// In units
constexpr float kShackleRadius = 3.2f;
// From the top of the body to the centre of the shackle's arc
constexpr float kClosedShackleHeight = 2.2f;
constexpr float kOpenShackleHeight = 2.75f;
// How much of the arc the open shackle lacks at its loose end, in radians
constexpr float kOpenShackleGap = 0.62f;
// ImGui takes so few for a small arc that its top becomes pointed
constexpr int kShackleSegments = 16;

} // namespace

void DrawPadlock(ImDrawList* draw, ImVec2 centre, const PadlockScale& scale, bool isOpen, ImU32 color)
{
	float unit = scale.unit;
	ImVec2 bodyMin(std::round(centre.x - 5.5f * unit), std::round(centre.y - unit));
	ImVec2 bodyMax(std::round(centre.x + 5.5f * unit), std::round(centre.y + 6.5f * unit));
	draw->AddRectFilled(bodyMin, bodyMax, color);

	float radius = kShackleRadius * unit;
	float height = isOpen ? kOpenShackleHeight : kClosedShackleHeight;
	float end = 2.0f * IM_PI - (isOpen ? kOpenShackleGap : 0.0f);
	ImVec2 arcCentre((bodyMin.x + bodyMax.x) * 0.5f, bodyMin.y - height * unit);
	draw->PathLineTo(ImVec2(arcCentre.x - radius, bodyMin.y));
	draw->PathArcTo(arcCentre, radius, IM_PI, end, kShackleSegments);
	if (!isOpen)
		draw->PathLineTo(ImVec2(arcCentre.x + radius, bodyMin.y));
	draw->PathStroke(color, ImDrawFlags_None, scale.lineWidth);
	if (isOpen)
	{
		ImVec2 looseEnd = arcCentre + ImVec2(std::cos(end), std::sin(end)) * radius;
		draw->AddCircleFilled(looseEnd, scale.lineWidth * 0.5f, color);
	}
}

} // namespace bevel::detail
