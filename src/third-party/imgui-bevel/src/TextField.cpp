// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/TextField.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>

namespace bevel
{

namespace
{

// Before and after the text, in px at 1x scale
constexpr float kTextPadding = 8.0f;

} // namespace

bool TextField::Render(std::string& text, const char* hint)
{
	if (!_isEditing)
	{
		// A longer text is cut, at the start of a UTF-8 character
		size_t length = std::min(text.size(), kMaxLength);
		while (length > 0 && length < text.size() && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80)
			--length;
		std::copy_n(text.data(), length, _text.data());
		_text[length] = '\0';
	}

	ImVec2 origin = ImGui::GetCursorScreenPos();
	float width = ImGui::CalcItemWidth();
	Bevel::DrawWell(
		ImGui::GetWindowDrawList(), ImRect(origin, origin + ImVec2(width, Bevel::FieldHeight())), WellKind::Field);

	detail::ScopedFont font(detail::TextRole::FieldValue);
	ImVec2 padding(std::round(kTextPadding * DpiScale()), (Bevel::FieldHeight() - ImGui::GetFontSize()) * 0.5f);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.text);
	ImGui::PushStyleColor(ImGuiCol_TextDisabled, GetStyle().colors.mutedText);
	ImGui::SetNextItemWidth(width);
	bool hasChanged = ImGui::InputTextWithHint(("##" + _id).c_str(), hint, _text.data(), _text.size());
	_isEditing = ImGui::IsItemActive();
	ImGui::PopStyleColor(3);
	ImGui::PopStyleVar(2);
	if (!hasChanged || text == _text.data())
		return false;
	text = _text.data();
	return true;
}

} // namespace bevel
