// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/NumberField.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>

namespace bevel
{

namespace
{

// Before and after the text, in px at 1x scale
constexpr float kTextPadding = 8.0f;

} // namespace

void NumberField::Show(double value)
{
	// The last three characters stay free: a point, a zero and the end. Adding 0 turns -0 into 0.
	auto [end, error] =
		std::to_chars(_text.data(), _text.data() + _text.size() - 3, value + 0.0, std::chars_format::fixed);
	if (error != std::errc())
		end = _text.data();
	else if (std::find(_text.data(), end, '.') == end)
	{
		*end++ = '.';
		*end++ = '0';
	}
	*end = '\0';
}

bool NumberField::Render(double& value, double min, double max)
{
	if (!_isEditing)
		Show(value);

	ImVec2 origin = ImGui::GetCursorScreenPos();
	float width = ImGui::CalcItemWidth();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	Bevel::DrawWell(draw, ImRect(origin, origin + ImVec2(width, Bevel::FieldHeight())), WellKind::Field);

	detail::ScopedFont font(detail::TextRole::FieldValue);
	ImVec2 padding(std::round(kTextPadding * DpiScale()), (Bevel::FieldHeight() - ImGui::GetFontSize()) * 0.5f);
	// The text ends before the unit
	float unitWidth = _unit.empty() ? 0.0f : ImGui::CalcTextSize(_unit.c_str()).x;
	if (!_unit.empty())
	{
		ImVec2 unitPos(origin.x + width - padding.x - unitWidth, origin.y + padding.y);
		draw->AddText(ImFloor(unitPos), GetStyle().colors.mutedText, _unit.c_str());
	}
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.text);
	ImGui::SetNextItemWidth(_unit.empty() ? width : width - unitWidth - padding.x);
	bool hasChanged = ImGui::InputText(("##" + _id).c_str(), _text.data(), _text.size(),
		ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);
	_isEditing = ImGui::IsItemActive();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(2);
	if (!hasChanged)
		return false;

	std::string_view text(_text.data());
	if (text.starts_with('+'))
		text.remove_prefix(1);
	double typed = 0.0;
	auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), typed);
	// An unfinished text, such as a sign without a number, changes nothing yet
	if (error != std::errc() || end != text.data() + text.size() || !std::isfinite(typed))
		return false;
	typed = std::clamp(typed, min, max);
	bool isNew = typed != value;
	value = typed;
	return isNew;
}

} // namespace bevel
