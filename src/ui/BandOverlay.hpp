// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/Band.hpp"
#include "ui/FrequencyAxis.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <optional>
#include <span>
#include <string>

namespace ui
{

// The band of a module that can be tuned, as the spectrum shows it
struct BandMarker
{
	modules::Band band;
	std::string tag; // "1 · USB · 14.200"
	double snapStep = 1; // Hz, for a new centre
	bool isSelected = false;
	bool canMove = true;
	bool canSetEdges = false;

	[[nodiscard]] double Snapped(double center) const;
};

// What the user did with one of the markers
struct BandAction
{
	// Move: while the user drags it. Tune: to where the user clicked beside the markers.
	enum class Kind { Select, Move, Tune, SetEdge };

	Kind kind = Kind::Select;
	size_t marker = 0; // the index
	double center = 0; // Hz, RF, for Move and Tune: on the marker's grid, but not yet inside the span
	modules::BandEdge edge = modules::BandEdge::Low; // for SetEdge
	double offset = 0; // Hz from the centre, for SetEdge
};

// The bands over the spectrum and the waterfall: a passband, a centre line and a tag each, and grips on the edges of
// the selected one. A click on the tag or the centre line selects, and dragging them moves the band if it can be moved;
// dragging an edge sets it, and selects too. A click beside them, or anywhere in the waterfall, tunes the selected one.
// Where the span ends inside a band that may be cut off, a hatched strip says how much is missing.
class BandOverlay final
{
public:
	// The areas are those of the spectrum and the waterfall. span: all that is received, of which the axis may show
	// only a part. The items that were drawn there before get the mouse first. The markers must keep their order from
	// frame to frame.
	[[nodiscard]] std::optional<BandAction> Render(const ImRect& spectrum, const ImRect& waterfall,
		const FrequencyAxis& axis, const modules::FrequencyRange& span, std::span<const BandMarker> markers);

private:
	enum class Part { Center, LowEdge, HighEdge };
	struct Hit
	{
		size_t marker;
		Part part;
	};

	[[nodiscard]] static ImRect TagRect(const ImRect& spectrum, const FrequencyAxis& axis, const BandMarker& marker);
	[[nodiscard]] static std::optional<Hit> HitAt(ImVec2 point, const ImRect& spectrum, const FrequencyAxis& axis,
		std::span<const BandMarker> markers);
	[[nodiscard]] std::optional<BandAction> HandleMouse(const ImRect& spectrum, const ImRect& waterfall,
		const FrequencyAxis& axis, std::span<const BandMarker> markers);
	[[nodiscard]] std::optional<BandAction> Drag(const FrequencyAxis& axis, std::span<const BandMarker> markers) const;
	// To the frequency that was clicked. Nothing without a selected marker that can be moved.
	[[nodiscard]] static std::optional<BandAction> TuneSelected(
		const FrequencyAxis& axis, std::span<const BandMarker> markers);
	static void DrawMarker(const ImRect& spectrum, const ImRect& waterfall, const FrequencyAxis& axis,
		const BandMarker& marker);
	[[nodiscard]] static float EdgePosition(const FrequencyAxis& axis, const BandMarker& marker, Part edge);
	// Under the bands, and the tag above them
	static void DrawEdgeLine(const ImRect& spectrum, const FrequencyAxis& axis, const BandMarker& marker, Part edge);
	static void DrawEdgeTag(const ImRect& spectrum, const FrequencyAxis& axis, const BandMarker& marker, Part edge);
	// At both ends of the span
	static void RenderCuts(const ImRect& spectrum, const ImRect& waterfall, const FrequencyAxis& axis,
		const modules::FrequencyRange& span, const BandMarker& marker);

	std::optional<Hit> _hit; // under the mouse, or where the left button went down while it is held
	double _draggedFromCenter = 0; // Hz
};

} // namespace ui
