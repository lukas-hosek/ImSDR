// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RailIcons.hpp"

#include <array>
#include <imgui_bevel/Icons.hpp>
#include <numbers>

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

void DrawSatellite(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::icons::IconScale(key);
	const ImVec2 centre = key.GetCenter();
	// The panels point to the lower left and the upper right
	const auto drawPart = [&](ImVec2 min, ImVec2 max)
	{
		const auto turned = [&](float x, float y)
		{
			return centre + ImVec2(x + y, y - x) * (scale / std::numbers::sqrt2_v<float>);
		};
		draw->AddQuadFilled(turned(min.x, min.y), turned(max.x, min.y), turned(max.x, max.y), turned(min.x, max.y),
			color);
	};
	drawPart(ImVec2(-2.2f, -2.4f), ImVec2(2.2f, 2.4f));
	drawPart(ImVec2(-8, -2), ImVec2(-3.6f, 2));
	drawPart(ImVec2(3.6f, -2), ImVec2(8, 2));
	// What it sends, to the lower right
	constexpr float kBeamStart = std::numbers::pi_v<float> / 4 - 0.534f;
	constexpr float kBeamEnd = std::numbers::pi_v<float> / 4 + 0.534f;
	draw->PathArcTo(centre + ImVec2(1.76f, 1.76f) * scale, 5 * scale, kBeamStart, kBeamEnd);
	draw->PathStroke(color, ImDrawFlags_None, kLineWidth * scale);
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
