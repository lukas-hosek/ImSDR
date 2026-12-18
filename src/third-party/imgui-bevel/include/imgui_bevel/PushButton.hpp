// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <string>

namespace bevel
{

// A raised key standing on its own, such as a form's Reset: a form field's height, its label in the small font
class PushButton
{
public:
	// The label doubles as the ImGui id, so it must be unique within the window
	explicit PushButton(std::string label) : _label(std::move(label)) {}

	// At the cursor; returns true when clicked. Greyed out, it can't be hovered or clicked.
	bool Render(bool isDisabled = false);

	[[nodiscard]] ImVec2 Size() const;

private:
	std::string _label;
};

} // namespace bevel
