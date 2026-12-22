// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/SpectrumNavigation.hpp"

#include <algorithm>
#include <cmath>

namespace ui
{

constexpr double kZoomPerNotch = 1.25;

std::optional<double> SpanGrid::Nearest(double center) const
{
	const double lowest = std::ceil((centers.lowest + offset) / step);
	const double highest = std::floor((centers.highest + offset) / step);
	if (lowest > highest)
		return std::nullopt;
	return std::clamp(std::round((center + offset) / step), lowest, highest) * step - offset;
}

std::optional<double> SpectrumNavigation::HandleMouse(
	const ImRect& area, const gpu::SpectrumRange& span, const std::optional<SpanGrid>& grid)
{
	HandleZoom(area, span);

	// ImGui's active item, as if the area were one: nothing else takes the mouse until the button is up
	ImGuiWindow* const window = ImGui::GetCurrentWindow();
	const ImGuiID id = window->GetID("navigation");
	if (_drag && (!ImGui::IsMouseDown(_drag->button) || ImGui::GetActiveID() != id || span.sampleRate <= 0))
	{
		if (ImGui::GetActiveID() == id)
			ImGui::ClearActiveID();
		_drag.reset();
	}
	if (!_drag)
	{
		BeginDrag(area, span);
		if (_drag)
			ImGui::SetActiveID(id, window);
		return std::nullopt;
	}
	ImGui::KeepAliveID(id);
	if (ImGui::GetIO().MouseDelta.x == 0)
		return std::nullopt;
	if (_drag->button == ImGuiMouseButton_Right)
		return DragSpan(area, span, grid);
	DragVisiblePart(area, span);
	return std::nullopt;
}

void SpectrumNavigation::RenderScrollBar(float width, const gpu::SpectrumRange& span)
{
	const modules::FrequencyRange visible = _zoom.Visible(span);
	const double lowest = span.centerFrequency - span.sampleRate / 2;
	double position = visible.lowest - lowest;
	if (_scrollBar.Render(position, visible.Width(), span.sampleRate, width))
		_zoom.MoveTo(lowest + position, span);
}

void SpectrumNavigation::HandleZoom(const ImRect& area, const gpu::SpectrumRange& span)
{
	const float notches = ImGui::GetIO().MouseWheel;
	// Pressing the wheel easily turns it a little
	if (notches == 0 || span.sampleRate <= 0 || ImGui::IsMouseDown(ImGuiMouseButton_Middle))
		return;
	// Also while the right button drags, but not while something else does
	const ImGuiHoveredFlags flags = _drag ? ImGuiHoveredFlags_AllowWhenBlockedByActiveItem : ImGuiHoveredFlags_None;
	if (!ImGui::IsWindowHovered(flags) || !ImGui::IsMouseHoveringRect(area.Min, area.Max))
		return;
	const FrequencyAxis before(_zoom.Visible(span), area.Min.x, area.GetWidth());
	_zoom.Magnify(std::pow(kZoomPerNotch, notches), before.FrequencyAt(ImGui::GetIO().MousePos.x), span);
}

void SpectrumNavigation::BeginDrag(const ImRect& area, const gpu::SpectrumRange& span)
{
	// The window doesn't count as hovered while something in it is dragged
	if (span.sampleRate <= 0 || !ImGui::IsWindowHovered() || !ImGui::IsMouseHoveringRect(area.Min, area.Max))
		return;
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		_drag = Drag{.button = ImGuiMouseButton_Right, .spanCenter = span.centerFrequency};
	else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
	{
		const FrequencyAxis axis(_zoom.Visible(span), area.Min.x, area.GetWidth());
		_drag = Drag{.button = ImGuiMouseButton_Middle,
			.grabbedOffset = axis.FrequencyAt(ImGui::GetIO().MousePos.x) - span.centerFrequency};
	}
}

std::optional<double> SpectrumNavigation::DragSpan(
	const ImRect& area, const gpu::SpectrumRange& span, const std::optional<SpanGrid>& grid)
{
	const double hzPerPixel = _zoom.Visible(span).Width() / static_cast<double>(area.GetWidth());
	_drag->spanCenter -= static_cast<double>(ImGui::GetIO().MouseDelta.x) * hzPerPixel;
	if (!grid)
		return RoundForDragging(_drag->spanCenter, hzPerPixel);
	// Otherwise a click that isn't quite still would already put a band that is off its grid onto it
	if (!ImGui::IsMouseDragging(ImGuiMouseButton_Right))
		return std::nullopt;
	return grid->Nearest(_drag->spanCenter);
}

void SpectrumNavigation::DragVisiblePart(const ImRect& area, const gpu::SpectrumRange& span)
{
	// From the frequency that was grabbed, not from the last position of the mouse: after an end of the span, the
	// picture waits until the mouse is back at that frequency
	const modules::FrequencyRange visible = _zoom.Visible(span);
	const FrequencyAxis axis(visible, area.Min.x, area.GetWidth());
	const double fromLowest = axis.FrequencyAt(ImGui::GetIO().MousePos.x) - visible.lowest;
	_zoom.MoveTo(span.centerFrequency + _drag->grabbedOffset - fromLowest, span);
}

} // namespace ui
