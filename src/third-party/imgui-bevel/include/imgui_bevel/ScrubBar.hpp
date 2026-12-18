// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <span>
#include <string>

namespace bevel
{

// A timeline in a sunken well, such as that of a recording. The part before the position is tinted and a raised accent
// grab marks the position. A click jumps there and a drag scrubs; over the well, a line and a raised tag show the time
// under the mouse. It can show a level along the whole length, and markers. Takes the next item width
// (ImGui::SetNextItemWidth).
class ScrubBar
{
public:
	// id must be unique within the window
	explicit ScrubBar(std::string id) : _id(std::move(id)) {}

	// At the cursor. Times are seconds. The envelope is a level from 0 to 1 at evenly spaced points over the whole
	// length; the markers are times. Returns true when the user moved position, which stays between 0 and length.
	// With a length of 0 there is nothing to move.
	bool Render(
		double& position, double length, std::span<const float> envelope = {}, std::span<const double> markers = {});

	[[nodiscard]] static float Height(); // in screen px
	// "23:24.0": minutes, seconds and tenths
	[[nodiscard]] static std::string FormatTime(double seconds);

private:
	// The x of a time; the track lies inside the well, so that the ends can be reached with the grab
	[[nodiscard]] static float XOf(const ImRect& track, double time, double length);
	static void DrawEnvelope(ImDrawList* draw, const ImRect& track, std::span<const float> envelope);
	static void DrawHoveredTime(ImDrawList* draw, const ImRect& well, float x, double time);

	std::string _id;
};

} // namespace bevel
