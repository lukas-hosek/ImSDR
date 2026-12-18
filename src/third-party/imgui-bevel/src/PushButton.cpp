// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/PushButton.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>

namespace bevel
{

namespace
{

// Either side of the label, in px at 1x scale
constexpr float kLabelPadding = 10.0f;

} // namespace

ImVec2 PushButton::Size() const
{
	detail::ScopedFont font(detail::TextRole::FieldValue);
	float width = ImGui::CalcTextSize(_label.c_str()).x + 2.0f * kLabelPadding * DpiScale();
	return ImVec2(std::round(width), Bevel::FieldHeight());
}

bool PushButton::Render(bool isDisabled)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect rect(origin, origin + Size());
	ImGuiID id = ImGui::GetID(_label.c_str());
	ImGui::ItemSize(rect);
	if (!ImGui::ItemAdd(rect, id))
		return false;

	bool hovered = false;
	bool held = false;
	bool pressed = !isDisabled && ImGui::ButtonBehavior(rect, id, &hovered, &held);

	KeyLook look = Bevel::LookOf(false, hovered, held && hovered, isDisabled);
	Bevel::DrawKey(window->DrawList, rect, look, true);

	// Unlike a toggle's muted label, a push button's reads as an action, so it starts bright
	ImU32 textColor = look == KeyLook::Idle ? GetStyle().colors.text : Bevel::KeyTextColor(look);
	detail::ScopedFont font(detail::TextRole::FieldValue);
	ImVec2 textSize = ImGui::CalcTextSize(_label.c_str());
	ImVec2 textPos = ImFloor(rect.Min + (rect.GetSize() - textSize) * 0.5f + Bevel::ContentOffset(look));
	window->DrawList->AddText(textPos, textColor, _label.c_str());
	return pressed;
}

} // namespace bevel
