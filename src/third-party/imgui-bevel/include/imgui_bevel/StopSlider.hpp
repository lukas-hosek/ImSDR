// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <string>

namespace bevel
{

// A slider over a fixed number of stops (gain steps, durations, buffer lengths) that shows text instead of the
// stop's index: a sunken well with a raised accent grab that snaps from stop to stop. Takes the next item width
// (ImGui::SetNextItemWidth) and a form field's height.
class StopSlider
{
public:
	// id must be unique within the window. With ticks, each stop gets a mark along the bottom of the well.
	explicit StopSlider(std::string id, bool ticks = false) : _id(std::move(id)), _ticks(ticks) {}

	// At the cursor; index is the current stop of stopCount. Returns true when the user moved it to another stop.
	bool Render(int& index, int stopCount, const std::string& text);

private:
	// Where the grab sits for stop index of stopCount in the well
	[[nodiscard]] static ImRect GrabRect(const ImRect& well, int index, int stopCount);
	void DrawTicks(ImDrawList* draw, const ImRect& well, int stopCount) const;

	std::string _id;
	bool _ticks;
};

} // namespace bevel
