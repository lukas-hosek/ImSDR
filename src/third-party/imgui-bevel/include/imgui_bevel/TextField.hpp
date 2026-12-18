// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <array>
#include <imgui.h>
#include <string>

namespace bevel
{

// A line of text that the user types into a sunken well, such as a name. It changes with every key, and Esc brings
// back the old text. Takes the next item width (ImGui::SetNextItemWidth) and a form field's height.
class TextField
{
public:
	static constexpr size_t kMaxLength = 63; // bytes of UTF-8

	// id must be unique within the window
	explicit TextField(std::string id) : _id(std::move(id)) {}

	// At the cursor; returns true when the user changed text. While it is empty, the hint stands there in a muted
	// colour.
	bool Render(std::string& text, const char* hint = nullptr);

private:
	std::string _id;
	std::array<char, kMaxLength + 1> _text{};
	bool _isEditing{false};
};

} // namespace bevel
