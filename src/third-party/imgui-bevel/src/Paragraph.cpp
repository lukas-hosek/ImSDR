// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Paragraph.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <imgui_internal.h>
#include <string_view>

namespace bevel
{

namespace
{

float LineHeight() { return std::round(ImGui::GetFontSize() * GetStyle().fonts.lineHeight); }

bool IsBlank(char character) { return character == ' ' || character == '\t'; }

// ImGui cuts a word that is longer than the line anywhere. The name of a file is easier to read if the line ends after
// an underscore. lineEnd is where ImGui ends it, before the end of the text.
const char* BreakAfterUnderscore(const char* line, const char* lineEnd)
{
	if (IsBlank(*lineEnd) || std::any_of(line, lineEnd, IsBlank))
		return lineEnd;
	const size_t underscore = std::string_view(line, lineEnd).rfind('_');
	return underscore == std::string_view::npos ? lineEnd : line + underscore + 1;
}

// Calls visit with the start and the end of each line
template <typename Visitor> void VisitLines(const char* text, float width, Visitor visit)
{
	const char* textEnd = text + std::strlen(text);
	const char* line = text;
	while (true)
	{
		const char* breakAt = std::find(line, textEnd, '\n');
		const char* lineEnd = breakAt;
		if (width > 0.0f)
			lineEnd = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), line, breakAt, width);
		if (lineEnd != breakAt)
			lineEnd = BreakAfterUnderscore(line, lineEnd);
		visit(line, lineEnd);
		if (lineEnd == breakAt)
		{
			if (breakAt == textEnd)
				return;
			line = breakAt + 1;
			continue;
		}
		// The spaces between two words go with the break
		line = std::find_if(lineEnd, breakAt,
			[](char character)
			{
				return character != ' ';
			});
	}
}

} // namespace

ImVec2 ParagraphSize(const char* text, float width)
{
	ImVec2 size;
	VisitLines(text, width,
		[&size](const char* line, const char* lineEnd)
		{
			size.x = ImMax(size.x, ImGui::CalcTextSize(line, lineEnd).x);
			size.y += LineHeight();
		});
	return size;
}

void Paragraph(const char* text, float width)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return;
	const ImVec2 origin(window->DC.CursorPos.x, window->DC.CursorPos.y + window->DC.CurrLineTextBaseOffset);
	const ImRect bounds(origin, origin + ParagraphSize(text, width));
	ImGui::ItemSize(bounds.GetSize(), 0.0f);
	if (!ImGui::ItemAdd(bounds, 0))
		return;
	// In the middle of its line
	float top = origin.y + std::floor((LineHeight() - ImGui::GetFontSize()) * 0.5f);
	const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
	VisitLines(text, width,
		[&top, &origin, color, window](const char* line, const char* lineEnd)
		{
			window->DrawList->AddText(ImVec2(origin.x, top), color, line, lineEnd);
			top += LineHeight();
		});
	// As a whole, without the breaks that only the width made, as ImGui does it for its own text
	if (ImGui::GetCurrentContext()->LogEnabled)
		ImGui::LogRenderedText(&origin, text);
}

void Tooltip(const char* text, float width)
{
	if (!ImGui::BeginTooltipEx(ImGuiTooltipFlags_OverridePrevious, ImGuiWindowFlags_None))
		return;
	const Fonts& fonts = GetStyle().fonts;
	ImGui::PushFont(fonts.regular, fonts.smallSize);
	Paragraph(text, width);
	ImGui::PopFont();
	ImGui::EndTooltip();
}

} // namespace bevel
