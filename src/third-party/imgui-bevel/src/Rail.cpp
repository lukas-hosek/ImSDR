// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Rail.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Icons.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>
#include <imgui_internal.h>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kWidth = 40.0f;
constexpr float kPaddingTop = 5.0f;
constexpr float kTroughGap = 6.0f;

float Scaled(float px) { return std::round(px * DpiScale()); }

} // namespace

Rail::Rail(std::string id) : _id(std::move(id)), _unfoldKey("unfold", {{.label = {}, .icon = icons::DrawChevronsRight}})
{
	_unfoldKey.SetVertical(true);
}

float Rail::Width() { return Scaled(kWidth); }

void Rail::Begin(float height, bool& isFolded)
{
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32_BLACK_TRANS);
	ImGui::BeginChild(_id.c_str(), ImVec2(Width(), height), ImGuiChildFlags_None,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleColor();
	const ImGuiWindow* window = ImGui::GetCurrentWindow();
	Bevel::DrawPanel(window->DrawList, window->Rect());
	ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, Scaled(kTroughGap));
	ImGui::SetCursorPosY(Scaled(kPaddingTop));
	if (Keys(_unfoldKey) == 0)
		isFolded = false;
}

int Rail::Keys(KeyGroup& keys, uint32_t onMask, uint32_t disabledMask)
{
	ImGui::SetCursorPosX(std::floor((Width() - keys.Width()) * 0.5f));
	return keys.Render(onMask, disabledMask);
}

int Rail::KeysAtBottom(KeyGroup& keys, uint32_t onMask, uint32_t disabledMask)
{
	const float top = ImGui::GetWindowHeight() - Scaled(kPaddingTop) - keys.TroughLength();
	// Never over the keys above, also in a rail that is too short for all of them
	ImGui::SetCursorPosY(ImMax(ImGui::GetCursorPosY(), top));
	return Keys(keys, onMask, disabledMask);
}

void Rail::End()
{
	ImGui::PopStyleVar();
	ImGui::EndChild();
}

} // namespace bevel
