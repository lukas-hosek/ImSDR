// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <string>

namespace bevel
{

// A sunken box with an accent check mark when on, then a caption, as tall as a form field
class Checkbox
{
public:
	// id must be unique within the window. It is kept apart from the caption, so the caption may change.
	explicit Checkbox(std::string id) : _id(std::move(id)) {}

	// At the cursor; flips value when clicked and returns true then
	bool Render(bool& value, const char* caption);

private:
	std::string _id;
};

} // namespace bevel
