// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <span>
#include <string>

namespace bevel
{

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

private:
	static void DrawField(ImDrawList* draw, const ImRect& field, const char* preview, bool hovered);
	// The open list; returns true when an option other than selectedIndex was picked
	static bool RenderOptions(
		ImGuiID popupId, const ImRect& field, int& selectedIndex, std::span<const std::string> options);

	std::string _id;
};

} // namespace bevel
