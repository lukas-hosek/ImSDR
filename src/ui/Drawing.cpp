// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/Drawing.hpp"

#include <cmath>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

float Scaled(float size) { return std::round(size * bevel::DpiScale()); }

void DrawCell(const ImRect& row, float left, ImU32 color, std::string_view text)
{
	const float top = std::floor(row.GetCenter().y - ImGui::GetFontSize() / 2);
	ImGui::GetWindowDrawList()->AddText(
		ImVec2(std::floor(left), top), color, text.data(), text.data() + text.size());
}

float TextWidth(std::string_view text) { return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x; }

void TextAt(ImVec2 position, ImU32 color, const std::string& text)
{
	ImGui::SetCursorScreenPos(position);
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::TextUnformatted(text.c_str());
	ImGui::PopStyleColor();
}

void TextLeftOf(float right, float top, ImU32 color, const std::string& text)
{
	TextAt(ImVec2(right - TextWidth(text), top), color, text);
}

void EndPlacedItems(ImVec2 origin, ImVec2 size)
{
	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(size);
}

} // namespace ui
