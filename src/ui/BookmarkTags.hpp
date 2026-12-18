// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "ui/FrequencyAxis.hpp"

#include <imgui_internal.h>
#include <optional>
#include <span>
#include <string>

namespace ui
{

// A bookmark as the spectrum shows it
struct BookmarkTag
{
	double frequency = 0; // Hz, RF
	std::string name;
	std::string tooltip;
	bool isEnabled = true; // else it is greyed out and can't be clicked
};

// The tags of the bookmarks along the bottom of the spectrum, each with a tick. Over the bands, which are drawn in
// between: the tags have to be hit before them, and painted after them.
class BookmarkTags final
{
public:
	// The index of the tag that the user clicked
	[[nodiscard]] std::optional<size_t> HandleClicks(
		const ImRect& spectrum, const FrequencyAxis& axis, std::span<const BookmarkTag> tags);
	void Draw(const ImRect& spectrum, const FrequencyAxis& axis, std::span<const BookmarkTag> tags) const;

private:
	[[nodiscard]] static bool IsVisible(const FrequencyAxis& axis, const BookmarkTag& tag);
	[[nodiscard]] static ImRect TagRect(const ImRect& spectrum, const FrequencyAxis& axis, const BookmarkTag& tag);

	std::optional<size_t> _hovered;
};

} // namespace ui
