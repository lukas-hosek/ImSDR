// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>

namespace bevel::detail
{

// The text the controls set in their own font; each role has a face and a size in GetStyle().fonts
enum class TextRole
{
	FormBody,
	FieldValue,
	SectionHeading,
	// Small print, and the label of a small sample key, such as a theme picker's "Aa"
	Caption,
	// Set apart from the text beside it, such as the note of a combo box's option
	Note,
};

// Pushes the role's face and size. A face the app didn't set falls back: semiBold and italic to regular, regular
// to the current font. Pop it with ImGui::PopFont().
void PushTextFont(TextRole role);

// Pushes the role's font for the lifetime of the object
class ScopedFont
{
public:
	explicit ScopedFont(TextRole role) { PushTextFont(role); }
	~ScopedFont() { ImGui::PopFont(); }
	ScopedFont(const ScopedFont&) = delete;
	ScopedFont& operator=(const ScopedFont&) = delete;
};

} // namespace bevel::detail
