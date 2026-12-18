// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <string>

namespace bevel
{

// Which way a scroll bar lies
enum class ScrollAxis
{
	// Below or above what it scrolls
	Horizontal,
	// Beside what it scrolls
	Vertical,
};

// A trough that stands for the whole of something, and in it a raised thumb for the part that is visible. Dragging the
// thumb moves that part, and a click beside the thumb brings its middle there. When everything is visible, the thumb
// fills the trough. The mouse wheel is left to the caller.
class ScrollBar
{
public:
	// id must be unique within the window
	ScrollBar(std::string id, ScrollAxis axis) : _id(std::move(id)), _axis(axis) {}

	// At the cursor, Thickness() wide and length long. position is where the visible part begins, from 0 to
	// total - visible; all three are in the same unit, whichever the caller likes. Returns true when the user moved it.
	bool Render(double& position, double visible, double total, float length);

	// In screen px
	[[nodiscard]] static float Thickness();

private:
	std::string _id;
	ScrollAxis _axis;
	// Between the start of the thumb and the mouse where the drag began
	float _grabOffset = 0.0f;
};

} // namespace bevel
