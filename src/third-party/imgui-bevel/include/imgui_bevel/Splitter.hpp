// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <string>

namespace bevel
{

// How the two regions lie that a splitter divides
enum class SplitAxis
{
	// One beside the other, such as a side panel and the main view
	Vertical,
	// One above the other
	Horizontal,
};

// The gap between two regions, with an etched grip in its middle. Dragging it moves the boundary.
class Splitter
{
public:
	// id must be unique within the window
	Splitter(std::string id, SplitAxis axis) : _id(std::move(id)), _axis(axis) {}

	// At the cursor, Thickness() wide and length long. size is that of the region before it, the left or upper one, in
	// screen px; it stays within minSize and maxSize. A double click sets it to defaultSize. Returns true when the user
	// changed it.
	bool Render(float& size, float minSize, float maxSize, float defaultSize, float length);

	// In screen px
	[[nodiscard]] static float Thickness();

private:
	std::string _id;
	SplitAxis _axis;
	// Between the boundary and the mouse where the drag began, so that the boundary doesn't jump to the mouse
	float _grabOffset = 0.0f;
};

} // namespace bevel
