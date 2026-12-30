// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/LevelMeter.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kFillRounding = 2.0f;
constexpr float kPeakWidth = 2.0f;
constexpr float kMarkWidth = 2.0f;
constexpr float kDashLength = 2.0f;
// Where the fill reaches the pure accent: earlier when it goes on to the warning
constexpr float kAccentAt = 0.7f;
constexpr float kAccentAtWhenClipped = 0.6f;

// How long a peak stays, and how much of the scale it then falls in a second
constexpr double kHoldSeconds = 0.75;
constexpr float kFallPerSecond = 1.0f;

void DrawGradient(ImDrawList* draw, const ImRect& rect, ImU32 left, ImU32 right, ImDrawFlags roundedCorners)
{
	int firstVertex = draw->VtxBuffer.Size;
	draw->AddRectFilled(rect.Min, rect.Max, IM_COL32_WHITE, std::round(kFillRounding * DpiScale()), roundedCorners);
	ImGui::ShadeVertsLinearColorGradientKeepAlpha(
		draw, firstVertex, draw->VtxBuffer.Size, rect.Min, ImVec2(rect.Max.x, rect.Min.y), left, right);
}

} // namespace

void LevelMeter::HoldPeak(float peak)
{
	double now = ImGui::GetTime();
	if (now - _heldSince > kHoldSeconds)
		_heldPeak = std::max(0.0f, _heldPeak - kFallPerSecond * ImGui::GetIO().DeltaTime);
	if (peak < _heldPeak || peak <= 0.0f)
		return;
	_heldPeak = std::min(peak, 1.0f);
	_heldSince = now;
}

void LevelMeter::Render(float level, float peak)
{
	// Also while it can't be seen, so that it doesn't show an old peak afterwards
	HoldPeak(peak);
	ImRect inside;
	if (!DrawWell(inside))
		return;
	bool isClipped = _heldPeak >= 1.0f;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	DrawFill(draw, inside, std::clamp(level, 0.0f, 1.0f), isClipped);
	if (_heldPeak > 0.0f)
	{
		float peakWidth = std::round(kPeakWidth * DpiScale());
		float left = std::round(inside.Min.x + (inside.GetWidth() - peakWidth) * _heldPeak);
		const Palette& colors = GetStyle().colors;
		draw->AddRectFilled(ImVec2(left, inside.Min.y), ImVec2(left + peakWidth, inside.Max.y),
			isClipped ? colors.warn : colors.text);
	}
	DrawMark(draw, inside);
}

void LevelMeter::RenderWithoutPeak(float level, bool isWarning)
{
	ImRect inside;
	if (!DrawWell(inside))
		return;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	DrawFill(draw, inside, std::clamp(level, 0.0f, 1.0f), isWarning);
	DrawMark(draw, inside);
}

void LevelMeter::RenderTooLow(float level)
{
	ImRect inside;
	if (!DrawWell(inside))
		return;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const float width = std::round(inside.GetWidth() * std::clamp(level, 0.0f, 1.0f));
	if (width > 0.0f)
		draw->AddRectFilled(inside.Min, ImVec2(inside.Min.x + width, inside.Max.y), GetStyle().colors.warn,
			std::round(kFillRounding * DpiScale()));
	DrawMark(draw, inside);
}

bool LevelMeter::DrawWell(ImRect& inside) const
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect item(origin, origin + ImVec2(ImGui::CalcItemWidth(), Bevel::FieldHeight()));
	ImGui::ItemSize(item);
	if (!ImGui::ItemAdd(item, 0))
		return false;

	float height = std::round(_height * DpiScale());
	float top = std::round(item.GetCenter().y - height * 0.5f);
	ImRect well(item.Min.x, top, item.Max.x, top + height);
	ImDrawList* draw = window->DrawList;
	Bevel::DrawWell(draw, well, WellKind::Field);

	float edge = Bevel::EdgeWidth();
	inside = ImRect(well.Min + ImVec2(edge, edge), well.Max - ImVec2(edge, edge));
	DrawHeadroom(draw, inside);
	// Between the fill or the peak and the well's edges
	inside.Expand(ImVec2(0.0f, -edge));
	return true;
}

void LevelMeter::DrawFill(ImDrawList* draw, const ImRect& inside, float level, bool isClipped) const
{
	const Palette& colors = GetStyle().colors;
	float width = std::round(inside.GetWidth() * level);
	if (width <= 0.0f)
		return;
	// Rounded corners need two halves of one gradient each
	float middle = std::round(inside.Min.x + width * (isClipped ? kAccentAtWhenClipped : kAccentAt));
	float right = inside.Min.x + width;
	DrawGradient(draw, ImRect(inside.Min, ImVec2(middle, inside.Max.y)), colors.grabShadow, colors.accent,
		ImDrawFlags_RoundCornersLeft);
	DrawGradient(draw, ImRect(ImVec2(middle, inside.Min.y), ImVec2(right, inside.Max.y)), colors.accent,
		isClipped ? colors.warn : colors.grabHighlight, ImDrawFlags_RoundCornersRight);
}

// Across the whole well, unlike the fill
void LevelMeter::DrawMark(ImDrawList* draw, const ImRect& inside) const
{
	if (!_mark)
		return;
	const float left = std::round(inside.Min.x + inside.GetWidth() * *_mark);
	const float edge = Bevel::EdgeWidth();
	draw->AddRectFilled(ImVec2(left, inside.Min.y - edge),
		ImVec2(left + std::round(kMarkWidth * DpiScale()), inside.Max.y + edge), GetStyle().colors.text);
}

void LevelMeter::DrawHeadroom(ImDrawList* draw, const ImRect& inside) const
{
	if (_headroom <= 0.0f)
		return;
	float dash = std::round(kDashLength * DpiScale());
	float left = std::round(inside.Max.x - inside.GetWidth() * _headroom);
	for (float top = inside.Min.y; top < inside.Max.y; top += 2.0f * dash)
	{
		ImVec2 end(left + Bevel::EdgeWidth(), std::min(top + dash, inside.Max.y));
		draw->AddRectFilled(ImVec2(left, top), end, GetStyle().colors.sliderTick);
	}
}

} // namespace bevel
