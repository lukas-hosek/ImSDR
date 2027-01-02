// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <string>
#include <vector>

namespace bevel
{

// A line of text that the user types into a sunken well, such as a name. It changes with every key, and Esc brings
// back the old text. Takes the next item width (ImGui::SetNextItemWidth) and a form field's height.
class TextField
{
public:
	static constexpr size_t kDefaultMaxLength = 63; // for a name

	// id must be unique within the window. maxLength is in bytes of UTF-8. A longer text is cut when it is edited.
	explicit TextField(std::string id, size_t maxLength = kDefaultMaxLength) : _id(std::move(id)), _text(maxLength + 1)
	{
	}

	// At the cursor; returns true when the user changed text. While it is empty, the hint stands there in a muted
	// colour.
	bool Render(std::string& text, const char* hint = nullptr);

private:
	std::string _id;
	std::vector<char> _text;
	bool _isEditing{false};
};

} // namespace bevel
