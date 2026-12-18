// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/BookmarkTags.hpp"

#include "ui/Drawing.hpp"

#include <cmath>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// Sizes in px at 1x scale
constexpr float kBookmarkFontSize = 10;
constexpr ImVec2 kBookmarkPadding(6, 4); // with the border and the line height of the plates
constexpr float kBookmarkBottom = 6;
constexpr float kBookmarkTickHeight = 8;
// Of the view, at either side: there, a tag would reach too far beyond the edge
constexpr double kBookmarkMargin = 0.02;

bool BookmarkTags::IsVisible(const FrequencyAxis& axis, const BookmarkTag& tag)
{
	const modules::FrequencyRange& visible = axis.Range();
	const double margin = kBookmarkMargin * visible.Width();
	return tag.frequency > visible.lowest + margin && tag.frequency < visible.highest - margin;
}

ImRect BookmarkTags::TagRect(const ImRect& spectrum, const FrequencyAxis& axis, const BookmarkTag& tag)
{
	ImGui::PushFont(nullptr, kBookmarkFontSize);
	const ImVec2 padding(Scaled(kBookmarkPadding.x), Scaled(kBookmarkPadding.y));
	const ImVec2 size = ImGui::CalcTextSize(tag.name.c_str()) + padding * 2;
	ImGui::PopFont();
	const ImVec2 min(std::round(axis.PositionOf(tag.frequency) - size.x / 2),
		spectrum.Max.y - Scaled(kBookmarkBottom) - size.y);
	return ImRect(min, min + size);
}

std::optional<size_t> BookmarkTags::HandleClicks(
	const ImRect& spectrum, const FrequencyAxis& axis, std::span<const BookmarkTag> tags)
{
	std::optional<size_t> clicked;
	_hovered.reset();
	ImGui::PushClipRect(spectrum.Min, spectrum.Max, true);
	ImGui::PushID("bookmarks");
	// Where two overlap, the later one lies on top. The one that comes first here gets the mouse.
	for (size_t index = tags.size(); index-- > 0;)
	{
		const BookmarkTag& tag = tags[index];
		if (!IsVisible(axis, tag))
			continue;
		const ImRect rect = TagRect(spectrum, axis, tag);
		ImGui::SetCursorScreenPos(rect.Min);
		ImGui::PushID(static_cast<int>(index));
		const bool isClicked = ImGui::InvisibleButton("tag", rect.GetSize());
		ImGui::PopID();
		if (ImGui::IsItemHovered())
		{
			_hovered = index;
			bevel::Tooltip(tag.tooltip.c_str());
			if (tag.isEnabled)
				ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		}
		if (isClicked && tag.isEnabled)
			clicked = index;
	}
	ImGui::PopID();
	ImGui::PopClipRect();
	return clicked;
}

void BookmarkTags::Draw(const ImRect& spectrum, const FrequencyAxis& axis, std::span<const BookmarkTag> tags) const
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	draw->PushClipRect(spectrum.Min, spectrum.Max, true);
	ImGui::PushFont(nullptr, kBookmarkFontSize);
	for (size_t index = 0; index < tags.size(); ++index)
	{
		const BookmarkTag& tag = tags[index];
		if (!IsVisible(axis, tag))
			continue;
		const ImRect rect = TagRect(spectrum, axis, tag);
		const float x = std::round(axis.PositionOf(tag.frequency));
		draw->AddRectFilled(ImVec2(x, rect.Min.y - Scaled(kBookmarkTickHeight)),
			ImVec2(x + bevel::Bevel::EdgeWidth(), rect.Min.y), colors.mutedText);
		bevel::Bevel::DrawTag(draw, rect);
		const ImU32 color = !tag.isEnabled ? colors.sliderTick
			: _hovered == index ? colors.accentText : colors.valueText;
		draw->AddText(rect.Min + ImVec2(Scaled(kBookmarkPadding.x), Scaled(kBookmarkPadding.y)), color,
			tag.name.c_str());
	}
	ImGui::PopFont();
	draw->PopClipRect();
}

} // namespace ui
