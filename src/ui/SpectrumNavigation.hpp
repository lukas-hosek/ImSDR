// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "ui/FrequencyAxis.hpp"

#include <imgui.h>
#include <imgui_bevel/ScrollBar.hpp>
#include <imgui_internal.h>
#include <optional>

namespace ui
{

// The grid of a band that moves along with the span's centre, for landing it there when the span is dragged
struct SpanGrid
{
	double offset = 0; // Hz, from the span's centre to the band's
	double step = 1; // Hz
	modules::FrequencyRange centers; // where the span's centre can be

	// The nearest centre of the span that puts the band on its grid. None if there is no such centre.
	[[nodiscard]] std::optional<double> Nearest(double center) const;
};

// Which part of the source's span is visible, and how the user gets to another one: the wheel zooms, the middle button
// and the scroll bar move the visible part, and the right button drags the whole span to another frequency.
class SpectrumNavigation final
{
public:
	[[nodiscard]] modules::FrequencyRange Visible(const gpu::SpectrumRange& span) const { return _zoom.Visible(span); }
	void Show(const modules::Band& band, const gpu::SpectrumRange& span) { _zoom.Show(band, span); }

	// The wheel and the drags that begin anywhere in the area, which is as wide as the visible part. Before everything
	// else there, so that it is already drawn with the new range, and doesn't take a button while another one drags.
	// Returns the new centre of the span in Hz while the user drags it, on the grid if there is one.
	[[nodiscard]] std::optional<double> HandleMouse(
		const ImRect& area, const gpu::SpectrumRange& span, const std::optional<SpanGrid>& grid);

	// At the cursor, bevel::ScrollBar::Thickness() high. Stands for the span, and its thumb for the visible part.
	void RenderScrollBar(float width, const gpu::SpectrumRange& span);

private:
	struct Drag
	{
		ImGuiMouseButton button = ImGuiMouseButton_Right;
		double spanCenter = 0; // Hz, not rounded, for the right button
		double grabbedOffset = 0; // Hz from the span's centre to the frequency under the mouse, for the middle button
	};

	void HandleZoom(const ImRect& area, const gpu::SpectrumRange& span);
	void BeginDrag(const ImRect& area, const gpu::SpectrumRange& span);
	[[nodiscard]] std::optional<double> DragSpan(
		const ImRect& area, const gpu::SpectrumRange& span, const std::optional<SpanGrid>& grid);
	void DragVisiblePart(const ImRect& area, const gpu::SpectrumRange& span);

	FrequencyZoom _zoom;
	std::optional<Drag> _drag; // while its button is down
	bevel::ScrollBar _scrollBar{"visible part", bevel::ScrollAxis::Horizontal};
};

} // namespace ui
