// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RailIcons.hpp"

#include <array>
#include <imgui_bevel/Icons.hpp>

namespace modules::icons
{

// As thick as the lines of imgui-bevel's icons, in the units of the points below
constexpr float kLineWidth = 2.0f;

void DrawAntenna(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::icons::IconScale(key);
	const ImVec2 centre = key.GetCenter();
	draw->AddLine(centre + ImVec2(0, 6) * scale, centre + ImVec2(0, -1) * scale, color, kLineWidth * scale);
	const std::array<ImVec2, 3> arms = {
		centre + ImVec2(-4, -6) * scale, centre + ImVec2(0, -1) * scale, centre + ImVec2(4, -6) * scale};
	draw->AddPolyline(arms.data(), static_cast<int>(arms.size()), color, ImDrawFlags_None, kLineWidth * scale);
}

void DrawWave(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::icons::IconScale(key);
	const ImVec2 centre = key.GetCenter();
	std::array<ImVec2, 6> points = {
		ImVec2(-6, -1), ImVec2(-4, -1), ImVec2(-2.5f, -5), ImVec2(0, 3), ImVec2(1.5f, -1), ImVec2(3, -1)};
	for (ImVec2& point : points)
		point = centre + point * scale;
	draw->AddPolyline(points.data(), static_cast<int>(points.size()), color, ImDrawFlags_None, kLineWidth * scale);
}

void DrawTape(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::icons::IconScale(key);
	const ImVec2 centre = key.GetCenter();
	const float radius = 2.6f * scale;
	draw->AddCircle(centre + ImVec2(-3.5f, 0) * scale, radius, color, 0, kLineWidth * scale);
	draw->AddCircle(centre + ImVec2(3.5f, 0) * scale, radius, color, 0, kLineWidth * scale);
	draw->AddLine(centre + ImVec2(-3.5f, 2.6f) * scale, centre + ImVec2(3.5f, 2.6f) * scale, color, kLineWidth * scale);
}

} // namespace modules::icons
