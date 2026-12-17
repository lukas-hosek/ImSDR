// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/ComboBox.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>
#include <vector>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kTextPadding = 8.0f;
constexpr float kArrowWidth = 8.0f;
constexpr float kArrowHeight = 5.0f;
// Between the arrow and the well's right edge
constexpr float kArrowMargin = 8.0f;
// Between an option's label and its note
constexpr float kNoteGap = 16.0f;

} // namespace

bool ComboBox::Render(int& selectedIndex, std::span<const std::string> options)
{
	bool validSelection = selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < options.size();
	ImRect field;
	ImGuiID popupId = RenderField(validSelection ? options[static_cast<size_t>(selectedIndex)].c_str() : "", field);
	if (popupId == 0)
		return false;

	std::vector<ComboOption> rows;
	rows.reserve(options.size());
	for (const std::string& option : options)
		rows.push_back({.label = option, .note = {}});
	int clicked = RenderList(popupId, field, selectedIndex, rows);
	if (clicked < 0 || clicked == selectedIndex)
		return false;
	selectedIndex = clicked;
	return true;
}

int ComboBox::Render(const std::string& preview, int selectedIndex, std::span<const ComboOption> options)
{
	ImRect field;
	ImGuiID popupId = RenderField(preview.c_str(), field);
	return popupId != 0 ? RenderList(popupId, field, selectedIndex, options) : -1;
}

ImGuiID ComboBox::RenderField(const char* preview, ImRect& field) const
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return 0;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	field = ImRect(origin, origin + ImVec2(ImGui::CalcItemWidth(), Bevel::FieldHeight()));
	ImGuiID id = ImGui::GetID(_id.c_str());
	ImGui::ItemSize(field);
	if (!ImGui::ItemAdd(field, id))
		return 0;

	// As ImGui::BeginCombo does it, so ImGui treats the list as this combo's popup
	bool hovered = false;
	bool held = false;
	bool pressed = ImGui::ButtonBehavior(field, id, &hovered, &held);
	ImGuiID popupId = ImHashStr("##ComboPopup", 0, id);
	bool popupOpen = ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_None);
	if (pressed && !popupOpen)
	{
		ImGui::OpenPopupEx(popupId, ImGuiPopupFlags_None);
		popupOpen = true;
	}
	DrawField(window->DrawList, field, preview, hovered || popupOpen);
	return popupOpen ? popupId : 0;
}

void ComboBox::DrawField(ImDrawList* draw, const ImRect& field, const char* preview, bool hovered)
{
	float scale = DpiScale();
	Bevel::DrawWell(draw, field, WellKind::Field);

	float arrowWidth = std::round(kArrowWidth * scale);
	float arrowHeight = std::round(kArrowHeight * scale);
	float arrowRight = field.Max.x - std::round(kArrowMargin * scale);
	float arrowTop = std::round(field.GetCenter().y - arrowHeight * 0.5f);
	ImU32 arrowColor = hovered ? GetStyle().colors.text : GetStyle().colors.valueText;
	draw->AddTriangleFilled(ImVec2(arrowRight - arrowWidth, arrowTop), ImVec2(arrowRight, arrowTop),
		ImVec2(arrowRight - arrowWidth * 0.5f, arrowTop + arrowHeight), arrowColor);

	// The preview stops short of the arrow
	detail::ScopedFont font(detail::TextRole::FieldValue);
	float textLeft = field.Min.x + std::round(kTextPadding * scale);
	float textRight = arrowRight - arrowWidth - std::round(kTextPadding * scale);
	ImVec2 textPos(textLeft, std::floor(field.GetCenter().y - ImGui::GetFontSize() * 0.5f));
	draw->PushClipRect(ImVec2(textLeft, field.Min.y), ImVec2(textRight, field.Max.y), true);
	draw->AddText(textPos, GetStyle().colors.text, preview);
	draw->PopClipRect();
}

int ComboBox::RenderList(
	ImGuiID popupId, const ImRect& field, int selectedIndex, std::span<const ComboOption> options)
{
	// The list draws its own raised frame, so ImGui's background and border stay out of the way
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
	bool open = ImGui::BeginComboPopup(popupId, field, ImGuiComboFlags_None);
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
	if (!open)
		return -1;

	ImGuiWindow* list = ImGui::GetCurrentWindow();
	Bevel::DrawRaised(list->DrawList, list->Rect());

	int clicked = -1;
	{
		// Popped before EndCombo: ImGui checks that a window pops the fonts it pushed
		detail::ScopedFont font(detail::TextRole::FieldValue);
		for (size_t index = 0; index < options.size(); ++index)
		{
			bool selected = static_cast<int>(index) == selectedIndex;
			ImGui::PushID(static_cast<int>(index));
			if (RenderOption(options[index], selected))
				clicked = static_cast<int>(index);
			ImGui::PopID();
			// Opening the list scrolls the current option into view
			if (selected && ImGui::IsWindowAppearing())
				ImGui::SetItemDefaultFocus();
		}
	}
	ImGui::EndCombo();
	return clicked;
}

bool ComboBox::RenderOption(const ComboOption& option, bool selected)
{
	float noteWidth = 0.0f;
	if (!option.note.empty())
	{
		detail::ScopedFont font(detail::TextRole::Note);
		noteWidth = ImGui::CalcTextSize(option.note.c_str()).x;
	}
	// Asks for the room that both texts need, so the list grows with its widest row, then fills the list's width
	float width = ImGui::CalcTextSize(option.label.c_str()).x;
	if (noteWidth > 0.0f)
		width += std::round(kNoteGap * DpiScale()) + noteWidth;
	ImVec2 labelPos = ImGui::GetCursorScreenPos();
	float noteRight = labelPos.x + ImGui::GetContentRegionAvail().x;
	ImGuiSelectableFlags flags = ImGuiSelectableFlags_SpanAvailWidth;
	if (!option.enabled)
		flags |= ImGuiSelectableFlags_Disabled;
	bool clicked = ImGui::Selectable("##option", selected, flags, ImVec2(width, 0.0f));

	// By hand, because ImGui would fade a disabled row's text instead of muting it
	const Palette& colors = GetStyle().colors;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddText(labelPos, option.enabled ? colors.text : colors.mutedText, option.label.c_str());
	if (noteWidth > 0.0f)
	{
		float labelHeight = ImGui::GetFontSize();
		detail::ScopedFont font(detail::TextRole::Note);
		float noteTop = labelPos.y + std::floor((labelHeight - ImGui::GetFontSize()) * 0.5f);
		draw->AddText(ImVec2(std::floor(noteRight - noteWidth), noteTop), colors.mutedText, option.note.c_str());
	}
	return clicked;
}

} // namespace bevel
