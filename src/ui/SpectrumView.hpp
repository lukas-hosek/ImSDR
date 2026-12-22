// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Waterfall.hpp"
#include "ui/BandOverlay.hpp"
#include "ui/BookmarkTags.hpp"
#include "ui/FrequencyAxis.hpp"
#include "ui/ImGuiImage.hpp"
#include "ui/SpectrumNavigation.hpp"

#include <imgui.h>
#include <imgui_bevel/Splitter.hpp>
#include <imgui_internal.h>
#include <optional>
#include <vector>

namespace ui
{

// The strength of the spectrum at one place on the screen
struct TracePoint
{
	float x;
	float power;
};

// One point for each pixel with the strongest of its bins, so that a narrow signal doesn't get lost. If the bins are
// wider than a pixel, one point for each bin.
void CalculateTrace(const gpu::SpectrumLine& line, const FrequencyAxis& axis, float left, float right,
	std::vector<TracePoint>& points);

// Reception is poor at the centre of the span, and nothing else shows it once the DC block has removed the spike
void DrawCenterLine(ImDrawList* draw, const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumRange& span,
	ImU32 color);

struct SpectrumViewSettings
{
	// The range of both the trace and the waterfall's colours, in whole dB
	float minDb = -120;
	float maxDb = -20;
	int palette = 0; // of WaterfallPalettes()
	float spectrumShare = 0.33f; // of the height that the spectrum and the waterfall have together

	void SetMinDb(float level);
	void SetMaxDb(float level);
	void SetLevels(float min, float max);
};

// What the user did in the spectrum view in one frame
struct SpectrumViewActions
{
	std::optional<double> sdrCenter; // Hz, RF, while the user drags the picture with the right button
	std::optional<BandAction> band;
	std::optional<size_t> bookmark; // the index of the tag that was clicked
};

// The spectrum, its axes and scroll bar, the waterfall, the bands of the modules and the bookmarks
class SpectrumView final
{
public:
	explicit SpectrumView(const gpu::Device& device) : _waterfallImage(device) {}

	// At the cursor. span is what the source receives now; the trace and the waterfall may still be older. dragGrid is
	// for dragging the span.
	[[nodiscard]] SpectrumViewActions Render(ImVec2 size, const gpu::SpectrumRange& span,
		const std::optional<SpanGrid>& dragGrid, const gpu::SpectrumLine& trace, gpu::Waterfall& waterfall,
		std::span<const BandMarker> bands, std::span<const BookmarkTag> bookmarks);

	// Brings a band into the visible part of the span
	void Show(const modules::Band& band, const gpu::SpectrumRange& span) { _navigation.Show(band, span); }

	// As of the last frame
	[[nodiscard]] float WaterfallRows() const { return _waterfallRows; }

	SpectrumViewSettings settings;

private:
	void RenderSpectrum(const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumRange& span,
		const gpu::SpectrumLine& trace);
	void DrawTrace(ImDrawList* draw, const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumLine& trace);
	void DrawLevelGrid(ImDrawList* draw, const ImRect& area) const;
	// Returns the new level while the user drags the label
	[[nodiscard]] float RenderLevelLimit(const char* id, const ImRect& area, bool isTop, float level);
	void DrawFrequencyAxis(const ImRect& area, const FrequencyAxis& axis) const;
	void RenderScrollBar(const ImRect& area, const gpu::SpectrumRange& span);
	void RenderSplitter(const ImRect& area, float regionsHeight);
	void RenderWaterfall(const ImRect& area, const FrequencyAxis& axis, const gpu::SpectrumRange& span,
		gpu::Waterfall& waterfall);

	SpectrumNavigation _navigation;
	std::vector<FrequencyTick> _ticks;
	std::vector<TracePoint> _trace;
	std::vector<ImVec2> _line;
	bevel::Splitter _splitter{"split", bevel::SplitAxis::Horizontal};
	float _waterfallRows = 0;
	BandOverlay _bandOverlay;
	BookmarkTags _bookmarkTags;
	// Both as the drag of a limit began, because it changes the scale of the axis
	float _draggedFromLevel = 0;
	float _dragDbPerPixel = 0;

	ImGuiImage _waterfallImage;
	// What the image shows
	gpu::WaterfallView _drawnView;
	uint64_t _drawnVersion = 0;
};

} // namespace ui
