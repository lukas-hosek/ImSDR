// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/BandOverlay.hpp"

#include "ui/Drawing.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// Sizes in px at 1x scale
constexpr float kTagFontSize = 11.0f;
// Between a tag's outer edge and its text: the border and the line height of the plates count too
constexpr ImVec2 kTagPadding(8, 5);
constexpr float kTagTop = 8;
constexpr ImVec2 kEdgeTagPadding(7, 4.5f);
constexpr float kEdgeTagGap = 8;
constexpr float kEdgeTagRise = 22; // its top above the grips
constexpr float kCenterZoneWidth = 12;
constexpr float kEdgeZoneWidth = 8;
constexpr ImVec2 kGripSize(6, 22);
// Of the spectrum's height, from the top
constexpr float kGripTop = 0.42f;
constexpr float kEdgeTagLevel = 0.44f;

struct BandOverlayColors
{
	ImU32 fill;
	ImU32 edge;
	ImU32 line;
	ImU32 tag;
	ImU32 waterfallFill;
	ImU32 waterfallEdge;

	static BandOverlayColors Of(bool isSelected)
	{
		const bevel::Palette& colors = bevel::GetStyle().colors;
		// The lightest accent would vanish in a light theme
		const ImU32 muted = bevel::GetStyle().isLight ? colors.accent : colors.accentTextHover;
		if (isSelected)
		{
			return {bevel::WithAlpha(colors.accent, 0.16f), bevel::WithAlpha(colors.accentText, 0.5f),
				colors.accentText, colors.accentText, bevel::WithAlpha(muted, 0.07f), bevel::WithAlpha(muted, 0.45f)};
		}
		return {bevel::WithAlpha(muted, 0.08f), bevel::WithAlpha(muted, 0.35f), colors.mutedText, colors.valueText,
			bevel::WithAlpha(muted, 0.07f), bevel::WithAlpha(muted, 0.3f)};
	}
};

std::optional<BandAction> BandOverlay::Render(const ImRect& spectrum, const ImRect& waterfall,
	const FrequencyAxis& axis, std::span<const BandMarker> markers)
{
	ImGuiWindow* const window = ImGui::GetCurrentWindow();
	const ImGuiID id = window->GetID("bands");
	if (_dragged && (_dragged->marker >= markers.size() || ImGui::GetActiveID() != id ||
			!ImGui::IsMouseDown(ImGuiMouseButton_Left)))
	{
		if (ImGui::GetActiveID() == id)
			ImGui::ClearActiveID();
		_dragged.reset();
	}

	const bool hasRange = axis.Range().Width() > 0;
	std::optional<Hit> hovered = _dragged;
	if (!_dragged && hasRange && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() &&
		ImGui::GetActiveID() == 0)
		hovered = HitAt(ImGui::GetIO().MousePos, spectrum, axis, markers);

	std::optional<BandAction> action;
	if (hovered && !_dragged && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		_dragged = hovered;
		_draggedFromCenter = markers[hovered->marker].band.center;
		_draggedFromX = ImGui::GetIO().MousePos.x;
		ImGui::SetActiveID(id, window);
		action = BandAction{.kind = BandAction::Kind::Select, .marker = hovered->marker};
	}
	else if (_dragged)
	{
		ImGui::KeepAliveID(id);
		action = Drag(axis, markers);
	}

	if (!hasRange)
		return action;
	const bool isOnEdge = hovered && hovered->part != Part::Center;
	if (isOnEdge)
		DrawEdgeLine(spectrum, axis, markers[hovered->marker], hovered->part);
	// The selected one on top
	for (const bool isSelected : {false, true})
	{
		for (const BandMarker& marker : markers)
		{
			if (marker.isSelected == isSelected)
				DrawMarker(spectrum, waterfall, axis, marker);
		}
	}
	if (isOnEdge)
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
	else if (hovered && markers[hovered->marker].canMove)
		ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	if (isOnEdge)
		DrawEdgeTag(spectrum, axis, markers[hovered->marker], hovered->part);
	return action;
}

ImRect BandOverlay::TagRect(const ImRect& spectrum, const FrequencyAxis& axis, const BandMarker& marker)
{
	ImGui::PushFont(nullptr, kTagFontSize);
	const ImVec2 padding(Scaled(kTagPadding.x), Scaled(kTagPadding.y));
	const ImVec2 size = ImGui::CalcTextSize(marker.tag.c_str()) + padding * 2;
	ImGui::PopFont();
	// It stays whole at the edges of the view
	const float left = std::clamp(std::round(axis.PositionOf(marker.band.center) - size.x / 2), spectrum.Min.x,
		std::max(spectrum.Min.x, spectrum.Max.x - size.x));
	const ImVec2 min(left, spectrum.Min.y + Scaled(kTagTop));
	return ImRect(min, min + size);
}

std::optional<BandOverlay::Hit> BandOverlay::HitAt(
	ImVec2 point, const ImRect& spectrum, const FrequencyAxis& axis, std::span<const BandMarker> markers)
{
	if (!spectrum.Contains(point))
		return std::nullopt;
	const auto hitMarker = [&](size_t index) -> std::optional<Hit>
	{
		const BandMarker& marker = markers[index];
		const modules::FrequencyRange& visible = axis.Range();
		const bool isCenterVisible = marker.band.center >= visible.lowest && marker.band.center <= visible.highest;
		const float center = axis.PositionOf(marker.band.center);
		const bool isOnCenter = TagRect(spectrum, axis, marker).Contains(point) ||
			std::abs(point.x - center) <= Scaled(kCenterZoneWidth) / 2;
		if (isCenterVisible && isOnCenter)
			return Hit{index, Part::Center};
		if (!marker.canSetEdges)
			return std::nullopt;
		if (std::abs(point.x - axis.PositionOf(marker.band.Lowest())) <= Scaled(kEdgeZoneWidth) / 2)
			return Hit{index, Part::LowEdge};
		if (std::abs(point.x - axis.PositionOf(marker.band.Highest())) <= Scaled(kEdgeZoneWidth) / 2)
			return Hit{index, Part::HighEdge};
		return std::nullopt;
	};
	// In the opposite order of drawing: what lies on top is hit first
	for (const bool isSelected : {true, false})
	{
		for (size_t index = markers.size(); index-- > 0;)
		{
			if (markers[index].isSelected != isSelected)
				continue;
			if (const std::optional<Hit> hit = hitMarker(index))
				return hit;
		}
	}
	return std::nullopt;
}

std::optional<BandAction> BandOverlay::Drag(const FrequencyAxis& axis, std::span<const BandMarker> markers)
{
	// A click only selects: a band off its grid would jump to it, and a hand that shakes would move it
	if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left))
		return std::nullopt;
	const BandMarker& marker = markers[_dragged->marker];
	const float x = ImGui::GetIO().MousePos.x;
	if (_dragged->part == Part::Center)
	{
		if (!marker.canMove)
			return std::nullopt;
		const double moved = _draggedFromCenter + axis.FrequencyAt(x) - axis.FrequencyAt(_draggedFromX);
		const double step = std::max(marker.snapStep, 1.0);
		const double center = std::round(moved / step) * step;
		if (center == marker.band.center)
			return std::nullopt;
		return BandAction{.kind = BandAction::Kind::Move, .marker = _dragged->marker, .center = center};
	}

	const double hzPerPixel = axis.FrequencyAt(x + 1) - axis.FrequencyAt(x);
	const double offset = RoundForDragging(axis.FrequencyAt(x) - marker.band.center, hzPerPixel);
	const bool isLow = _dragged->part == Part::LowEdge;
	if (offset == (isLow ? marker.band.lowEdge : marker.band.highEdge))
		return std::nullopt;
	return BandAction{.kind = BandAction::Kind::SetEdge, .marker = _dragged->marker,
		.edge = isLow ? modules::BandEdge::Low : modules::BandEdge::High, .offset = offset};
}

void BandOverlay::DrawMarker(
	const ImRect& spectrum, const ImRect& waterfall, const FrequencyAxis& axis, const BandMarker& marker)
{
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	const BandOverlayColors colors = BandOverlayColors::Of(marker.isSelected);
	const float edge = bevel::Bevel::EdgeWidth();
	const float low = std::round(axis.PositionOf(marker.band.Lowest()));
	const float high = std::round(axis.PositionOf(marker.band.Highest()));
	const float center = std::round(axis.PositionOf(marker.band.center));

	draw->PushClipRect(spectrum.Min, spectrum.Max, true);
	draw->AddRectFilled(ImVec2(low, spectrum.Min.y), ImVec2(high + edge, spectrum.Max.y), colors.fill);
	draw->AddRectFilled(ImVec2(low, spectrum.Min.y), ImVec2(low + edge, spectrum.Max.y), colors.edge);
	draw->AddRectFilled(ImVec2(high, spectrum.Min.y), ImVec2(high + edge, spectrum.Max.y), colors.edge);
	draw->AddRectFilled(ImVec2(center, spectrum.Min.y), ImVec2(center + edge, spectrum.Max.y), colors.line);
	if (marker.isSelected && marker.canSetEdges)
	{
		const ImVec2 gripSize(Scaled(kGripSize.x), Scaled(kGripSize.y));
		const float top = std::round(spectrum.Min.y + spectrum.GetHeight() * kGripTop);
		for (const float x : {low, high})
		{
			const ImVec2 min(x + std::floor((edge - gripSize.x) / 2), top);
			bevel::Bevel::DrawGrab(draw, ImRect(min, min + gripSize));
		}
	}
	const modules::FrequencyRange& visible = axis.Range();
	if (marker.band.center >= visible.lowest && marker.band.center <= visible.highest)
	{
		const ImRect tag = TagRect(spectrum, axis, marker);
		bevel::Bevel::DrawTag(draw, tag);
		ImGui::PushFont(nullptr, kTagFontSize);
		draw->AddText(tag.Min + ImVec2(Scaled(kTagPadding.x), Scaled(kTagPadding.y)), colors.tag, marker.tag.c_str());
		ImGui::PopFont();
	}
	draw->PopClipRect();

	draw->PushClipRect(waterfall.Min, waterfall.Max, true);
	draw->AddRectFilled(ImVec2(low, waterfall.Min.y), ImVec2(high + edge, waterfall.Max.y), colors.waterfallFill);
	for (const float x : {low, high})
		DrawDashedLine(draw, ImVec2(x, waterfall.Min.y), waterfall.GetHeight(), true, colors.waterfallEdge);
	draw->PopClipRect();
}

float BandOverlay::EdgePosition(const FrequencyAxis& axis, const BandMarker& marker, Part edge)
{
	return std::round(axis.PositionOf(edge == Part::LowEdge ? marker.band.Lowest() : marker.band.Highest()));
}

void BandOverlay::DrawEdgeLine(const ImRect& spectrum, const FrequencyAxis& axis, const BandMarker& marker, Part edge)
{
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	draw->PushClipRect(spectrum.Min, spectrum.Max, true);
	DrawDashedLine(draw, ImVec2(EdgePosition(axis, marker, edge), spectrum.Min.y), spectrum.GetHeight(), true,
		bevel::GetStyle().colors.accentText);
	draw->PopClipRect();
}

void BandOverlay::DrawEdgeTag(const ImRect& spectrum, const FrequencyAxis& axis, const BandMarker& marker, Part edge)
{
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	const ImU32 color = bevel::GetStyle().colors.accentText;
	const bool isLow = edge == Part::LowEdge;
	const double offset = isLow ? marker.band.lowEdge : marker.band.highEdge;
	const float x = EdgePosition(axis, marker, edge);
	draw->PushClipRect(spectrum.Min, spectrum.Max, true);

	const std::string text = std::format("{} {:.0f} Hz", isLow ? "low" : "high", std::abs(offset));
	ImGui::PushFont(nullptr, kTagFontSize);
	const ImVec2 padding(Scaled(kEdgeTagPadding.x), Scaled(kEdgeTagPadding.y));
	const ImVec2 size = ImGui::CalcTextSize(text.c_str()) + padding * 2;
	const float gap = Scaled(kEdgeTagGap);
	// On the other side if it doesn't fit
	const float left = x + gap + size.x <= spectrum.Max.x ? x + gap : x - gap - size.x;
	const ImVec2 min(left, std::round(spectrum.Min.y + spectrum.GetHeight() * kEdgeTagLevel) - Scaled(kEdgeTagRise));
	bevel::Bevel::DrawTag(draw, ImRect(min, min + size));
	draw->AddText(min + padding, color, text.c_str());
	ImGui::PopFont();
	draw->PopClipRect();
}

} // namespace ui
