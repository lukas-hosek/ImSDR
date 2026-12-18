// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <span>
#include <string>
#include <vector>

namespace bevel
{

// One row of a ComboBox's list
struct ComboOption
{
	std::string label;
	// Small and italic at the row's right end, such as why the option can't be picked
	std::string note;
	bool enabled = true;
	// A strip of colours before the label, spread evenly from left to right, such as those of a colour map. The field
	// shows the strip of the selected option.
	std::vector<ImU32> swatch{};
};

// A drop-down list: a sunken well showing the current option and an arrow; a click opens the options in a raised
// list under it. Takes the next item width (ImGui::SetNextItemWidth) and a form field's height. The caller owns the
// selection and maps its index to a value.
class ComboBox
{
public:
	// id must be unique within the window
	explicit ComboBox(std::string id) : _id(std::move(id)) {}

	// At the cursor; selectedIndex picks one of options (none when out of range). Returns true when the user picked
	// another option.
	bool Render(int& selectedIndex, std::span<const std::string> options);

	// For options that do more than choose a value, such as one that opens a dialog. The field shows any text as its
	// preview, and the caller decides what a click means. Returns the index of the option clicked this frame, also if
	// it is the selected one, or -1.
	int Render(const std::string& preview, int selectedIndex, std::span<const ComboOption> options);

private:
	// The field at the cursor; returns the list's popup if it is open, or 0
	ImGuiID RenderField(const char* preview, std::span<const ImU32> swatch, ImRect& field) const;
	static void DrawField(
		ImDrawList* draw, const ImRect& field, const char* preview, std::span<const ImU32> swatch, bool hovered);
	// The open list; returns the option clicked, or -1
	static int RenderList(
		ImGuiID popupId, const ImRect& field, int selectedIndex, std::span<const ComboOption> options);
	// Returns true when it was clicked
	static bool RenderOption(const ComboOption& option, bool selected);

	std::string _id;
};

} // namespace bevel
