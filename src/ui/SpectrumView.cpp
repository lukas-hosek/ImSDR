// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/SpectrumView.hpp"

#include "base/Decibels.hpp"
#include "ui/Drawing.hpp"
#include "ui/WaterfallPalette.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// Sizes in px at 1x scale
constexpr float kLabelFontSize = 10.0f;
constexpr float kFrequencyAxisHeight = 20.0f;
constexpr float kTraceWidth = 1.25f;
constexpr float kWaterfallCenterLineAlpha = 0.3f;
constexpr float kMinSpectrumHeight = 80.0f;
constexpr float kMinWaterfallHeight = 60.0f;
constexpr float kMinTickSpacing = 80.0f;

constexpr float kLevelGridDb = 20;
constexpr float kMinLevelRangeDb = 20;
constexpr float kLowestLevelDb = -160;
constexpr float kHighestLevelDb = 20;

static ImU32 Mixed(ImU32 from, ImU32 to, float amount)
{
	const ImVec4 mixed =
		ImLerp(ImGui::ColorConvertU32ToFloat4(from), ImGui::ColorConvertU32ToFloat4(to), amount);
	return ImGui::ColorConvertFloat4ToU32(mixed);
}

static ImU32 GridColor()
{
	// In a light theme the well's highlight is nearly white, so its lines have to come from the shadow
	const bevel::Palette& colors = bevel::GetStyle().colors;
	return bevel::GetStyle().isLight ? Mixed(colors.wellFill, colors.wellShadow, 0.18f)
		: Mixed(colors.wellFill, colors.wellHighlight, 0.5f);
}

void CalculateTrace(const gpu::SpectrumLine& line, const FrequencyAxis& axis, float left, float right,
	std::vector<TracePoint>& points)
{
	points.clear();
	const int64_t size = static_cast<int64_t>(line.power.size());
	if (size == 0)
		return;
	const double binWidth = line.range.sampleRate / static_cast<double>(size);
	// A bin lies around its frequency, and the centre has bin size / 2
	const auto binAt = [&](float x)
	{
		const double fromCentre = (axis.FrequencyAt(x) - line.range.centerFrequency) / binWidth;
		return static_cast<int64_t>(std::floor(fromCentre + 0.5)) + size / 2;
	};
	if (binAt(left + 1) - binAt(left) >= 1)
	{
		for (float x = left; x < right; ++x)
		{
			const int64_t bin = binAt(x);
			const int64_t first = std::max<int64_t>(bin, 0);
			const int64_t end = std::min(std::max(binAt(x + 1), bin + 1), size);
			if (first < end)
				points.push_back({x + 0.5f, *std::max_element(&line.power[0] + first, &line.power[0] + end)});
		}
		return;
	}
	// One more on either side, so that the line reaches the edges
	const int64_t end = std::min(binAt(right) + 2, size);
	for (int64_t bin = std::max<int64_t>(binAt(left) - 1, 0); bin < end; ++bin)
	{
		const double frequency = line.range.centerFrequency + static_cast<double>(bin - size / 2) * binWidth;
		points.push_back({axis.PositionOf(frequency), line.power[static_cast<size_t>(bin)]});
	}
}

void SpectrumViewSettings::SetMinDb(float level)
{
	minDb = std::min(std::max(std::round(level), kLowestLevelDb), maxDb - kMinLevelRangeDb);
}

void SpectrumViewSettings::SetMaxDb(float level)
{
	maxDb = std::max(std::min(std::round(level), kHighestLevelDb), minDb + kMinLevelRangeDb);
}

void SpectrumViewSettings::SetLevels(float min, float max)
{
	maxDb = std::clamp(std::round(max), kLowestLevelDb + kMinLevelRangeDb, kHighestLevelDb);
	minDb = std::clamp(std::round(min), kLowestLevelDb, maxDb - kMinLevelRangeDb);
}

SpectrumViewActions SpectrumView::Render(ImVec2 size, const gpu::SpectrumRange& span, const gpu::SpectrumLine& trace,
	gpu::Waterfall& waterfall, std::span<const BandMarker> bands, std::span<const BookmarkTag> bookmarks)
{
	const ImVec2 origin = ImFloor(ImGui::GetCursorScreenPos());
	const ImRect well(origin, origin + ImFloor(size));
	ImGui::Dummy(size);
	const ImVec2 afterwards = ImGui::GetCursorScreenPos();
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	bevel::Bevel::DrawWell(draw, well, bevel::WellKind::Trough);

	ImRect area = well;
	area.Expand(-bevel::Bevel::EdgeWidth());
	const float axisHeight = Scaled(kFrequencyAxisHeight);
	// What the spectrum and the waterfall share
	const float regionsHeight =
		area.GetHeight() - axisHeight - bevel::ScrollBar::Thickness() - bevel::Splitter::Thickness();
	if (area.GetWidth() < 1 || regionsHeight < Scaled(kMinSpectrumHeight + kMinWaterfallHeight))
		return {};

	ImGui::PushID("spectrum");
	ImGui::PushFont(nullptr, kLabelFontSize);
	const float spectrumHeight = std::clamp(std::round(regionsHeight * settings.spectrumShare),
		Scaled(kMinSpectrumHeight), regionsHeight - Scaled(kMinWaterfallHeight));
	const float axisTop = area.Min.y + spectrumHeight;
	const float scrollBarTop = axisTop + axisHeight;
	const float splitterTop = scrollBarTop + bevel::ScrollBar::Thickness();
	const float waterfallTop = splitterTop + bevel::Splitter::Thickness();
	const ImRect spectrumArea(area.Min, ImVec2(area.Max.x, axisTop));
	const ImRect waterfallArea(area.Min.x, waterfallTop, area.Max.x, area.Max.y);

	// First, so that this frame is already drawn with the new range
	SpectrumViewActions actions{.sdrCenter = _navigation.HandleMouse(area, span)};
	RenderScrollBar(ImRect(area.Min.x, scrollBarTop, area.Max.x, splitterTop), span);
	const FrequencyAxis axis(_navigation.Visible(span), area.Min.x, area.GetWidth());
	_ticks = span.sampleRate > 0 ? axis.Ticks(Scaled(kMinTickSpacing)) : std::vector<FrequencyTick>();

	RenderSpectrum(spectrumArea, axis, span, trace);
	DrawFrequencyAxis(ImRect(area.Min.x, axisTop, area.Max.x, scrollBarTop), axis);
	RenderWaterfall(waterfallArea, axis, span, waterfall);
	RenderSplitter(ImRect(area.Min.x, splitterTop, area.Max.x, waterfallTop), regionsHeight);
	// Last, as they lie over everything, but give way to the items drawn before
	actions.bookmark = _bookmarkTags.HandleClicks(spectrumArea, axis, bookmarks);
	actions.band = _bandOverlay.Render(spectrumArea, waterfallArea, axis, bands);
	_bookmarkTags.Draw(spectrumArea, axis, bookmarks);
	ImGui::PopFont();
	ImGui::PopID();
	ImGui::SetCursorScreenPos(afterwards);
	return actions;
}

void SpectrumView::RenderSpectrum(const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumRange& span,
	const gpu::SpectrumLine& trace)
{
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	draw->PushClipRect(area.Min, area.Max, true);
	const float edge = bevel::Bevel::EdgeWidth();
	for (const FrequencyTick& tick : _ticks)
	{
		const float x = std::floor(axis.PositionOf(tick.frequency));
		draw->AddRectFilled(ImVec2(x, area.Min.y), ImVec2(x + edge, area.Max.y), GridColor());
	}
	DrawLevelGrid(draw, area);
	DrawCenterLine(area, axis, span, bevel::GetStyle().colors.sliderTick);
	if (axis.Range().Width() > 0)
		DrawTrace(draw, area, axis, trace);
	settings.SetMaxDb(RenderLevelLimit("max", area, true, settings.maxDb));
	settings.SetMinDb(RenderLevelLimit("min", area, false, settings.minDb));
	draw->PopClipRect();
}

void SpectrumView::DrawTrace(
	ImDrawList* draw, const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumLine& trace)
{
	CalculateTrace(trace, axis, area.Min.x, area.Max.x, _trace);
	const float pixelsPerDb = area.GetHeight() / (settings.maxDb - settings.minDb);
	_line.clear();
	for (const TracePoint& point : _trace)
	{
		const float fromTop = (settings.maxDb - base::PowerToDb(point.power)) * pixelsPerDb;
		// A power of 0 has no level, and is infinitely far down
		_line.emplace_back(point.x, area.Min.y + std::clamp(fromTop, 0.0f, area.GetHeight()));
	}

	const bevel::Palette& colors = bevel::GetStyle().colors;
	const bool isLight = bevel::GetStyle().isLight;
	const ImU32 fill = bevel::WithAlpha(colors.accent, isLight ? 0.12f : 0.13f);
	// Not antialiased: the soft edges of two pieces would show as a line where they meet
	const ImDrawListFlags flags = draw->Flags;
	draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
	for (size_t index = 1; index < _line.size(); ++index)
	{
		const ImVec2 from = _line[index - 1];
		const ImVec2 to = _line[index];
		draw->AddQuadFilled(from, to, ImVec2(to.x, area.Max.y), ImVec2(from.x, area.Max.y), fill);
	}
	draw->Flags = flags;
	draw->AddPolyline(_line.data(), static_cast<int>(_line.size()),
		isLight ? colors.accentText : colors.accentTextHover, ImDrawFlags_None, kTraceWidth * bevel::DpiScale());
}

void SpectrumView::DrawLevelGrid(ImDrawList* draw, const ImRect& area) const
{
	const float edge = bevel::Bevel::EdgeWidth();
	const float lineHeight = ImGui::GetTextLineHeight();
	const float pixelsPerDb = area.GetHeight() / (settings.maxDb - settings.minDb);
	// The line at the upper limit itself would lie on the edge
	float level = std::ceil((settings.maxDb - 1) / kLevelGridDb) * kLevelGridDb;
	for (; level > settings.minDb; level -= kLevelGridDb)
	{
		const float y = std::round(area.Min.y + (settings.maxDb - level) * pixelsPerDb);
		draw->AddRectFilled(ImVec2(area.Min.x, y), ImVec2(area.Max.x, y + edge), GridColor());
		// The labels of the limits need their space
		if (y - area.Min.y < 2 * lineHeight || area.Max.y - y < 2 * lineHeight)
			continue;
		draw->AddText(ImVec2(area.Min.x + Scaled(6), std::round(y - lineHeight / 2)),
			bevel::GetStyle().colors.mutedText, std::format("{:.0f}", level).c_str());
	}
}

// Reception is poor there, and nothing else shows it once the DC block has removed the spike. The line is drawn before
// everything that the user works with.
void SpectrumView::DrawCenterLine(
	const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumRange& span, ImU32 color)
{
	const modules::FrequencyRange& visible = axis.Range();
	if (span.centerFrequency <= visible.lowest || span.centerFrequency >= visible.highest)
		return;
	const float x = std::floor(axis.PositionOf(span.centerFrequency));
	DrawDashedLine(ImGui::GetWindowDrawList(), ImVec2(x, area.Min.y), area.GetHeight(), true, color);
}

float SpectrumView::RenderLevelLimit(const char* id, const ImRect& area, bool isTop, float level)
{
	const std::string text = std::format("{:.0f} dB", level);
	const ImVec2 padding(Scaled(5), Scaled(3));
	const ImVec2 size = ImGui::CalcTextSize(text.c_str()) + padding * 2;
	const ImVec2 margin(Scaled(3), Scaled(2));
	const ImVec2 min(area.Min.x + margin.x, isTop ? area.Min.y + margin.y : area.Max.y - margin.y - size.y);
	ImGui::SetCursorScreenPos(min);
	ImGui::InvisibleButton(id, size);
	const bool isDragged = ImGui::IsItemActive();
	if (ImGui::IsItemActivated())
	{
		_draggedFromLevel = level;
		_dragDbPerPixel = (settings.maxDb - settings.minDb) / area.GetHeight();
	}

	ImDrawList* const draw = ImGui::GetWindowDrawList();
	const bevel::Palette& colors = bevel::GetStyle().colors;
	if (ImGui::IsItemHovered() || isDragged)
	{
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
		const float y = isTop ? area.Min.y : area.Max.y - bevel::Bevel::EdgeWidth();
		DrawDashedLine(draw, ImVec2(area.Min.x, y), area.GetWidth(), false, colors.accentText);
		bevel::Bevel::DrawTag(draw, ImRect(min, min + size));
		draw->AddText(min + padding, colors.accentText, text.c_str());
	}
	else
		draw->AddText(min + padding, colors.valueText, text.c_str());

	if (!isDragged)
		return level;
	return _draggedFromLevel - ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0).y * _dragDbPerPixel;
}

void SpectrumView::DrawFrequencyAxis(const ImRect& area, const FrequencyAxis& axis) const
{
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const float edge = bevel::Bevel::EdgeWidth();
	draw->AddRectFilled(area.Min, area.Max, Mixed(colors.background, colors.popoverBg, 1.0f / 3));
	draw->AddRectFilled(area.Min, ImVec2(area.Max.x, area.Min.y + edge), colors.outline);
	draw->AddRectFilled(ImVec2(area.Min.x, area.Max.y - edge), area.Max, colors.outline);

	const float textTop = std::round(area.GetCenter().y - ImGui::GetTextLineHeight() / 2);
	const char* const unit = "MHz";
	const float unitLeft = area.Max.x - Scaled(6) - ImGui::CalcTextSize(unit).x;
	draw->AddText(ImVec2(unitLeft, textTop), colors.mutedText, unit);
	for (const FrequencyTick& tick : _ticks)
	{
		const float width = ImGui::CalcTextSize(tick.label.c_str()).x;
		const float left = std::round(axis.PositionOf(tick.frequency) - width / 2);
		if (left >= area.Min.x + Scaled(2) && left + width < unitLeft - Scaled(6))
			draw->AddText(ImVec2(left, textTop), colors.valueText, tick.label.c_str());
	}
}

void SpectrumView::RenderScrollBar(const ImRect& area, const gpu::SpectrumRange& span)
{
	// Shows in the corners of the scroll bar
	ImGui::GetWindowDrawList()->AddRectFilled(area.Min, area.Max, bevel::GetStyle().colors.background);
	ImGui::SetCursorScreenPos(area.Min);
	_navigation.RenderScrollBar(area.GetWidth(), span);
}

void SpectrumView::RenderSplitter(const ImRect& area, float regionsHeight)
{
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	const bevel::Palette& colors = bevel::GetStyle().colors;
	draw->AddRectFilled(area.Min, area.Max, colors.background);
	draw->AddRectFilled(
		ImVec2(area.Min.x, area.Max.y - bevel::Bevel::EdgeWidth()), area.Max, colors.outline);

	ImGui::SetCursorScreenPos(area.Min);
	float height = std::round(regionsHeight * settings.spectrumShare);
	const float defaultHeight = std::round(regionsHeight * SpectrumViewSettings().spectrumShare);
	if (_splitter.Render(height, Scaled(kMinSpectrumHeight), regionsHeight - Scaled(kMinWaterfallHeight),
			defaultHeight, area.GetWidth()))
		settings.spectrumShare = height / regionsHeight;
}

void SpectrumView::RenderWaterfall(const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumRange& span,
	gpu::Waterfall& waterfall)
{
	if (axis.Range().Width() <= 0)
		return;
	// One row of the history for each pixel of the screen, which are more than ImGui's units on some desktops
	const ImVec2 size = area.GetSize() * ImGui::GetIO().DisplayFramebufferScale;
	_waterfallRows = size.y;
	const std::span<const WaterfallPalette> palettes = WaterfallPalettes();
	const size_t palette = std::clamp<size_t>(static_cast<size_t>(settings.palette), 0, palettes.size() - 1);
	const gpu::WaterfallView view{
		.width = static_cast<uint32_t>(std::lround(size.x)),
		.height = static_cast<uint32_t>(std::lround(size.y)),
		.lowestFrequency = axis.Range().lowest,
		.highestFrequency = axis.Range().highest,
		.minDb = settings.minDb,
		.maxDb = settings.maxDb,
		.colors = palettes[palette].Colors(),
		.background = bevel::GetStyle().colors.wellFill,
	};
	const VkExtent2D extent{view.width, view.height};
	const bool isNew = _waterfallImage.Reserve(extent);
	if (isNew || view != _drawnView || waterfall.Version() != _drawnVersion)
	{
		waterfall.Draw(view, _waterfallImage.Image());
		_drawnView = view;
		_drawnVersion = waterfall.Version();
	}
	_waterfallImage.Draw(ImGui::GetWindowDrawList(), area.Min, area.Max, extent,
		bevel::Bevel::FrameRadius() - bevel::Bevel::EdgeWidth(), ImDrawFlags_RoundCornersBottom);
	// The waterfall is dark in every theme
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImU32 lightColor = bevel::GetStyle().isLight ? colors.popoverBg : colors.valueText;
	DrawCenterLine(area, axis, span, bevel::WithAlpha(lightColor, kWaterfallCenterLineAlpha));
}

} // namespace ui
