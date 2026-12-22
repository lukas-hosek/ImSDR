// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>

namespace bevel
{

// How a key looks this frame
enum class KeyLook
{
	Idle,
	Hovered,
	// Mouse down on a key that isn't latched on
	Held,
	// Latched on: a selected segment, a running toggle, an open popover
	On,
	OnHovered,
	Disabled,
	// Greyed out, but still showing that it is on, such as a setting that can't be changed at the moment
	DisabledOn,
};

// What a well holds: keys (a trough), or a value (slider, combo box, checkbox)
enum class WellKind
{
	Trough,
	Field,
};

// Which way a raised panel's notch points: up at a key above the panel, down at a key below it, or sideways
enum class NotchDirection
{
	Up,
	Down,
	Left,
	Right,
};

// Paints the bevelled controls, lit from the top left: raised keys with a light top/left edge and a dark bottom/right
// one, wells sunk into the surface with the edges swapped, a raised popover and etched frames. Draw-list only: the
// controls do the interaction and call it to paint. The colours come from GetStyle().colors.
class Bevel
{
public:
	// Radii and the edge width in screen px at the current DPI scale. The radii follow GetStyle().cornerRadius.
	[[nodiscard]] static float KeyRadius();
	[[nodiscard]] static float FrameRadius();
	[[nodiscard]] static float GrabRadius();
	// One px at 1x; whole pixels at any scale, so the edges stay crisp
	[[nodiscard]] static float EdgeWidth();

	// Height of the wells and push buttons in a form, such as a settings popover
	[[nodiscard]] static float FieldHeight();

	[[nodiscard]] static KeyLook LookOf(bool on, bool hovered, bool held, bool disabled);
	// Whether a key with this look is latched on, also greyed out
	[[nodiscard]] static bool IsOn(KeyLook look);

	// A standalone key (not in a trough) also gets a dark ring around it
	static void DrawKey(ImDrawList* draw, const ImRect& rect, KeyLook look, bool standalone);
	[[nodiscard]] static ImU32 KeyFaceColor(KeyLook look);
	[[nodiscard]] static ImU32 KeyTextColor(KeyLook look);
	// A sunk key's label moves down and right by one edge
	[[nodiscard]] static ImVec2 ContentOffset(KeyLook look);

	static void DrawWell(ImDrawList* draw, const ImRect& rect, WellKind kind);
	static void DrawGrab(ImDrawList* draw, const ImRect& rect);
	// The popover's frame, with a soft drop shadow under it
	static void DrawRaised(ImDrawList* draw, const ImRect& rect);
	// The same for a whole window that has just begun. ImGui has drawn its scrollbar by then, which stays on top.
	static void DrawRaisedWindow(const ImGuiWindow& window);
	// The frame of a docked window: the same, but with no shadow, as it belongs to the window around it
	static void DrawPanel(ImDrawList* draw, const ImRect& rect);
	// The background of a small label that floats over other content: raised like a popover, but with no shadow
	static void DrawTag(ImDrawList* draw, const ImRect& rect);
	// The notch on a raised panel's edge, pointing away from the panel at the key that opened it. x and y are the
	// middle of its base, on that edge.
	static void DrawNotch(ImDrawList* draw, float x, float y, NotchDirection direction);
	// How far the middle of a notch has to stay from the panel's corners
	[[nodiscard]] static float NotchMargin();
	// Between the key that opens a popover and the popover, room for the notch
	[[nodiscard]] static float PopoverAnchorGap();
	// A child window's groove: a dark line with a light one inside it at the top/left and outside it at the
	// bottom/right
	static void DrawEtchedFrame(ImDrawList* draw, const ImRect& rect);
	// A horizontal rule two edges tall, dark over light, with its top at y
	static void DrawEtchedRule(ImDrawList* draw, float left, float right, float y);
	// Height DrawEtchedRule takes
	[[nodiscard]] static float RuleHeight();
	// The background of a row in a list
	static void DrawListRow(ImDrawList* draw, const ImRect& rect, bool selected, bool hovered, bool held);
	// Says that something is locked, beside its label. It fits into a square of PadlockSize.
	static void DrawPadlock(ImDrawList* draw, ImVec2 centre, ImU32 color);
	[[nodiscard]] static float PadlockSize();

private:
	// The halves of a rectangle's outline: top and left, or bottom and right. Each half takes half of the top-right and
	// bottom-left corners.
	enum class Half
	{
		TopLeft,
		BottomRight,
	};

	// A rounded fill, then the light top/left and the dark bottom/right edges inside it
	static void DrawBevelRect(
		ImDrawList* draw, const ImRect& rect, ImU32 fill, ImU32 light, ImU32 dark, float rounding);
	// Strokes one half of the outline one edge wide, just inside rect
	static void StrokeHalf(ImDrawList* draw, const ImRect& rect, Half half, ImU32 color, float rounding);
	// Strokes the whole outline one edge wide, just inside rect
	static void StrokeOutline(ImDrawList* draw, const ImRect& rect, ImU32 color, float rounding);
	static void DrawRaisedFace(ImDrawList* draw, const ImRect& rect, float rounding);
	static void DrawDropShadow(ImDrawList* draw, const ImRect& rect, float rounding);
	// Whole pixels, so the one-pixel edges land on pixel centres
	[[nodiscard]] static ImRect Snapped(const ImRect& rect);
	[[nodiscard]] static ImRect Expanded(const ImRect& rect, float amount);
};

} // namespace bevel
