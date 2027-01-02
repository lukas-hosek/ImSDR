// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Icons.hpp"
#include "Padlock.hpp"
#include "imgui_bevel/Style.hpp"
#include <array>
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
// Of the icons drawn with lines
constexpr float kLineWidth = 2.0f;

// Two chevrons side by side, pointing left, or right with direction -1
void DrawChevrons(ImDrawList* draw, const ImRect& key, ImU32 color, float direction)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	for (float tip : {1.0f, -3.0f})
	{
		std::array<ImVec2, 3> points{ImVec2(tip + 4.0f, -4.0f), ImVec2(tip, 0.0f), ImVec2(tip + 4.0f, 4.0f)};
		for (ImVec2& point : points)
			point = centre + ImVec2(point.x * direction, point.y) * scale;
		draw->AddPolyline(points.data(), static_cast<int>(points.size()), color, ImDrawFlags_None, kLineWidth * scale);
	}
}

// A ribbon with a notch at its bottom
void DrawRibbon(ImDrawList* draw, ImVec2 centre, float halfWidth, float scale, ImU32 color)
{
	const std::array<ImVec2, 5> points{ImVec2(-halfWidth, -6.0f), ImVec2(halfWidth, -6.0f), ImVec2(halfWidth, 6.0f),
		ImVec2(0.0f, 2.5f), ImVec2(-halfWidth, 6.0f)};
	for (const ImVec2& point : points)
		draw->PathLineTo(centre + point * scale);
	draw->PathFillConcave(color);
}

void DrawPadlockIcon(ImDrawList* draw, const ImRect& key, bool isOpen, ImU32 color)
{
	// The square of 16 units in which the design draws it is as large as the font
	float unit = IconScale(key) * kDesignFontSize / 16.0f;
	detail::DrawPadlock(draw, key.GetCenter(), {.unit = unit, .lineWidth = 2.0f * unit}, isOpen, color);
}

} // namespace

float IconScale(const ImRect& key) { return (key.GetHeight() - kRoomAroundFont * DpiScale()) / kDesignFontSize; }

void DrawPlay(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	// Optically centred: a triangle's mass sits left of its bounding box centre
	draw->AddTriangleFilled(centre + ImVec2(-3.5f, -4.5f) * scale, centre + ImVec2(4.5f, 0.0f) * scale,
		centre + ImVec2(-3.5f, 4.5f) * scale, color);
}

void DrawToStart(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	draw->AddRectFilled(centre + ImVec2(-5.0f, -5.0f) * scale, centre + ImVec2(-3.0f, 5.0f) * scale, color);
	draw->AddTriangleFilled(centre + ImVec2(5.0f, -5.0f) * scale, centre + ImVec2(5.0f, 5.0f) * scale,
		centre + ImVec2(-2.0f, 0.0f) * scale, color);
}

void DrawStop(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	draw->AddRectFilled(centre + ImVec2(-4.0f, -4.0f) * scale, centre + ImVec2(4.0f, 4.0f) * scale, color);
}

void DrawEject(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	draw->AddTriangleFilled(centre + ImVec2(-5.0f, 1.0f) * scale, centre + ImVec2(0.0f, -5.0f) * scale,
		centre + ImVec2(5.0f, 1.0f) * scale, color);
	draw->AddRectFilled(centre + ImVec2(-5.0f, 3.0f) * scale, centre + ImVec2(5.0f, 5.0f) * scale, color);
}

void DrawCog(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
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

void DrawPlus(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	draw->AddLine(centre + ImVec2(-5.0f, 0.0f) * scale, centre + ImVec2(5.0f, 0.0f) * scale, color, kLineWidth * scale);
	draw->AddLine(centre + ImVec2(0.0f, -5.0f) * scale, centre + ImVec2(0.0f, 5.0f) * scale, color, kLineWidth * scale);
}

void DrawCross(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	draw->AddLine(
		centre + ImVec2(-3.5f, -3.5f) * scale, centre + ImVec2(3.5f, 3.5f) * scale, color, kLineWidth * scale);
	draw->AddLine(
		centre + ImVec2(3.5f, -3.5f) * scale, centre + ImVec2(-3.5f, 3.5f) * scale, color, kLineWidth * scale);
}

void DrawEllipsis(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	for (float x : {-6.0f, 0.0f, 6.0f})
		draw->AddCircleFilled(key.GetCenter() + ImVec2(x * scale, 0.0f), 1.8f * scale, color);
}

void DrawRecord(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	draw->AddCircleFilled(key.GetCenter(), 3.2f * IconScale(key), color);
}

void DrawRecordRing(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	draw->AddCircle(key.GetCenter(), 2.6f * scale, color, 0, 1.4f * scale);
}

void DrawBookmark(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	DrawRibbon(draw, key.GetCenter(), 4.0f, IconScale(key), color);
}

void DrawBookmarkPlus(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float scale = IconScale(key);
	ImVec2 centre = key.GetCenter();
	DrawRibbon(draw, centre + ImVec2(-2.5f, 0.0f) * scale, 3.5f, scale, color);
	ImVec2 plus = centre + ImVec2(5.0f, -2.0f) * scale;
	constexpr float kPlusLineWidth = 1.6f;
	draw->AddLine(plus - ImVec2(3.0f, 0.0f) * scale, plus + ImVec2(3.0f, 0.0f) * scale, color, kPlusLineWidth * scale);
	draw->AddLine(plus - ImVec2(0.0f, 3.0f) * scale, plus + ImVec2(0.0f, 3.0f) * scale, color, kPlusLineWidth * scale);
}

void DrawPadlock(ImDrawList* draw, const ImRect& key, ImU32 color) { DrawPadlockIcon(draw, key, false, color); }

void DrawPadlockOpen(ImDrawList* draw, const ImRect& key, ImU32 color) { DrawPadlockIcon(draw, key, true, color); }

void DrawChevronsLeft(ImDrawList* draw, const ImRect& key, ImU32 color) { DrawChevrons(draw, key, color, 1.0f); }

void DrawChevronsRight(ImDrawList* draw, const ImRect& key, ImU32 color) { DrawChevrons(draw, key, color, -1.0f); }

} // namespace bevel::icons
