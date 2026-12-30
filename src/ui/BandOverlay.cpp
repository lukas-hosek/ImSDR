// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/BandOverlay.hpp"

#include "modules/panels/PlotDrawing.hpp"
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

double BandMarker::Snapped(double center) const
{
	const double step = std::max(snapStep, 1.0);
	return std::round(center / step) * step;
}

std::optional<BandAction> BandOverlay::Render(const ImRect& spectrum, const ImRect& waterfall,
	const FrequencyAxis& axis, std::span<const BandMarker> markers)
{
	if (axis.Range().Width() <= 0)
		return std::nullopt;
	const std::optional<BandAction> action = HandleMouse(spectrum, waterfall, axis, markers);
	const bool isOnEdge = _hit && _hit->part != Part::Center;
	if (isOnEdge)
		DrawEdgeLine(spectrum, axis, markers[_hit->marker], _hit->part);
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
	{
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		DrawEdgeTag(spectrum, axis, markers[_hit->marker], _hit->part);
	}
	else if (_hit && markers[_hit->marker].canMove)
		ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
	return action;
}

std::optional<BandAction> BandOverlay::HandleMouse(const ImRect& spectrum, const ImRect& waterfall,
	const FrequencyAxis& axis, std::span<const BandMarker> markers)
{
	const ImRect area(spectrum.Min, waterfall.Max);
	const ImGuiID id = ImGui::GetID("bands");
	ImGui::ItemAdd(area, id, nullptr, ImGuiItemFlags_NoNav);
	bool isHovered = false;
	bool isHeld = false;
	const bool isClicked = ImGui::ButtonBehavior(area, id, &isHovered, &isHeld);
	if (_hit && _hit->marker >= markers.size())
		_hit.reset();

	const ImVec2 mouse = ImGui::GetIO().MousePos;
	if (isClicked && !_hit && (spectrum.Contains(mouse) || waterfall.Contains(mouse)))
		return TuneSelected(axis, markers);
	if (isHeld && !ImGui::IsItemActivated())
		return _hit ? Drag(axis, markers) : std::nullopt;
	_hit = isHovered ? HitAt(mouse, spectrum, axis, markers) : std::nullopt;
	if (!isHeld || !_hit)
		return std::nullopt;
	_draggedFromCenter = markers[_hit->marker].band.center;
	return BandAction{.kind = BandAction::Kind::Select, .marker = _hit->marker};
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

std::optional<BandAction> BandOverlay::Drag(
	const FrequencyAxis& axis, std::span<const BandMarker> markers) const
{
	// A click only selects: a band off its grid would jump to it, and a hand that shakes would move it
	if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left))
		return std::nullopt;
	const BandMarker& marker = markers[_hit->marker];
	const float x = ImGui::GetIO().MousePos.x;
	if (_hit->part == Part::Center)
	{
		if (!marker.canMove)
			return std::nullopt;
		const float fromX = ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left].x;
		const double center = marker.Snapped(_draggedFromCenter + axis.FrequencyAt(x) - axis.FrequencyAt(fromX));
		if (center == marker.band.center)
			return std::nullopt;
		return BandAction{.kind = BandAction::Kind::Move, .marker = _hit->marker, .center = center};
	}

	const double hzPerPixel = axis.FrequencyAt(x + 1) - axis.FrequencyAt(x);
	const double offset = RoundForDragging(axis.FrequencyAt(x) - marker.band.center, hzPerPixel);
	const bool isLow = _hit->part == Part::LowEdge;
	if (offset == (isLow ? marker.band.lowEdge : marker.band.highEdge))
		return std::nullopt;
	return BandAction{.kind = BandAction::Kind::SetEdge, .marker = _hit->marker,
		.edge = isLow ? modules::BandEdge::Low : modules::BandEdge::High, .offset = offset};
}

std::optional<BandAction> BandOverlay::TuneSelected(
	const FrequencyAxis& axis, std::span<const BandMarker> markers)
{
	// Not at the end of a drag that missed a tag, nor with the second click of a double click: with the offset lock on,
	// another signal is under the mouse by then
	const ImGuiIO& io = ImGui::GetIO();
	if (ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left) || io.MouseClickedLastCount[ImGuiMouseButton_Left] > 1)
		return std::nullopt;
	const auto selected = std::ranges::find(markers, true, &BandMarker::isSelected);
	if (selected == markers.end() || !selected->canMove)
		return std::nullopt;
	return BandAction{.kind = BandAction::Kind::Tune, .marker = static_cast<size_t>(selected - markers.begin()),
		.center = selected->Snapped(axis.FrequencyAt(io.MousePos.x))};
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
		modules::DrawDashedLine(draw, ImVec2(x, waterfall.Min.y), waterfall.GetHeight(), true, colors.waterfallEdge);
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
	modules::DrawDashedLine(draw, ImVec2(EdgePosition(axis, marker, edge), spectrum.Min.y), spectrum.GetHeight(), true,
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
