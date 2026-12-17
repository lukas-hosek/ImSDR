// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Icons.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>
#include <numbers>

namespace bevel::icons
{

namespace
{

// The icons are drawn for a toolbar key with a 15 px font. In smaller keys they shrink with the font, in px at 1x
// scale.
constexpr float kDesignFontSize = 15.0f;
constexpr float kRoomAroundFont = 8.0f;

float ScaleOf(const ImRect& key) { return (key.GetHeight() - kRoomAroundFont * DpiScale()) / kDesignFontSize; }

} // namespace

void DrawPlay(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = ScaleOf(key);
	ImVec2 centre = key.GetCenter();
	// Optically centred: a triangle's mass sits left of its bounding box centre
	draw->AddTriangleFilled(centre + ImVec2(-3.5f, -4.5f) * scale, centre + ImVec2(4.5f, 0.0f) * scale,
		centre + ImVec2(-3.5f, 4.5f) * scale, color);
}

void DrawCog(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = ScaleOf(key);
	ImVec2 centre = key.GetCenter();
	constexpr int kTeeth = 8;
	// A ring with eight square teeth around it
	draw->AddCircle(centre, 4.4f * scale, color, 0, 2.0f * scale);
	for (int tooth = 0; tooth < kTeeth; ++tooth)
	{
		float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(tooth) / kTeeth;
		ImVec2 direction(std::cos(angle), std::sin(angle));
		draw->AddLine(centre + direction * 5.0f * scale, centre + direction * 7.2f * scale, color, 2.4f * scale);
	}
}

} // namespace bevel::icons
