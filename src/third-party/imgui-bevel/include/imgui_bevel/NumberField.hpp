// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <array>
#include <imgui.h>
#include <string>

namespace bevel
{

// A number that the user types into a sunken well. It changes with every key as long as the text is a number, and Esc
// brings back the old one. Takes the next item width (ImGui::SetNextItemWidth) and a form field's height.
class NumberField
{
public:
	// id must be unique within the window
	explicit NumberField(std::string id) : _id(std::move(id)) {}

	// Shown at the field's right end, such as "MHz"; none by default
	void SetUnit(std::string unit) { _unit = std::move(unit); }

	// At the cursor; returns true when the user changed value, which stays between min and max
	bool Render(double& value, double min, double max);

private:
	// As short as possible, with at least one decimal
	void Show(double value);

	std::string _id;
	std::string _unit;
	std::array<char, 32> _text{};
	bool _isEditing{false};
};

} // namespace bevel
