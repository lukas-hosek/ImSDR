// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/ComboBox.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>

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

} // namespace

bool ComboBox::Render(int& selectedIndex, std::span<const std::string> options)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect field(origin, origin + ImVec2(ImGui::CalcItemWidth(), Bevel::FieldHeight()));
	ImGuiID id = ImGui::GetID(_id.c_str());
	ImGui::ItemSize(field);
	if (!ImGui::ItemAdd(field, id))
		return false;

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

	bool validSelection = selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < options.size();
	const char* preview = validSelection ? options[static_cast<size_t>(selectedIndex)].c_str() : "";
	DrawField(window->DrawList, field, preview, hovered || popupOpen);

	if (!popupOpen)
		return false;
	return RenderOptions(popupId, field, selectedIndex, options);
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

bool ComboBox::RenderOptions(
	ImGuiID popupId, const ImRect& field, int& selectedIndex, std::span<const std::string> options)
{
	// The list draws its own raised frame, so ImGui's background and border stay out of the way
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
	bool open = ImGui::BeginComboPopup(popupId, field, ImGuiComboFlags_None);
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
	if (!open)
		return false;

	ImGuiWindow* list = ImGui::GetCurrentWindow();
	Bevel::DrawRaised(list->DrawList, list->Rect());

	bool changed = false;
	{
		// Popped before EndCombo: ImGui checks that a window pops the fonts it pushed
		detail::ScopedFont font(detail::TextRole::FieldValue);
		for (size_t index = 0; index < options.size(); ++index)
		{
			bool selected = static_cast<int>(index) == selectedIndex;
			if (ImGui::Selectable(options[index].c_str(), selected) && !selected)
			{
				selectedIndex = static_cast<int>(index);
				changed = true;
			}
			// Opening the list scrolls the current option into view
			if (selected && ImGui::IsWindowAppearing())
				ImGui::SetItemDefaultFocus();
		}
	}
	ImGui::EndCombo();
	return changed;
}

} // namespace bevel
