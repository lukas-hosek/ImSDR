// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/SidePanel.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Form.hpp"
#include "imgui_bevel/Icons.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kHeadingInsetLeft = 9.0f;
constexpr float kHeadingInsetRight = 6.0f;
constexpr float kWindowGap = 8.0f;
constexpr float kScrollbarGap = 4.0f;
// Of the visible height, at most, for one notch of the wheel
constexpr float kWheelStepShare = 0.67f;
constexpr float kWheelStepLines = 5.0f;

float Scaled(float px) { return std::round(px * DpiScale()); }

} // namespace

SidePanel::SidePanel(std::string id)
	: _id(std::move(id)), _foldKey("fold", {{.label = {}, .icon = icons::DrawChevronsLeft}})
{
}

bool SidePanel::Begin(const char* title, ImVec2 size, bool& isFolded)
{
	// One item for the caller, with the scrollbar beside the column
	ImGui::BeginGroup();
	ImGui::PushID(_id.c_str());
	const float scrollbarRoom = _isOverfull ? ScrollBar::Thickness() + Scaled(kScrollbarGap) : 0.0f;
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32_BLACK_TRANS);
	// The scrollbar is its own, which looks like the other controls
	const bool isVisible = ImGui::BeginChild(
		"column", ImVec2(size.x - scrollbarRoom, size.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
	ImGui::PopStyleColor();
	_column = ImGui::GetCurrentWindow();
	_roomAboveRest = 0.0f;
	_restTop = -1.0f;
	ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, Scaled(kWindowGap));
	if (Section(title, _foldKey) == 0)
		isFolded = true;
	return isVisible;
}

void SidePanel::End()
{
	ImGui::PopStyleVar();
	ImGuiWindow& column = *_column;
	// Without the room that only fills the column, or a window that has just grown would show the scrollbar for a frame
	const float contentHeight = column.DC.CursorMaxPos.y - column.DC.CursorStartPos.y - _roomAboveRest;
	if (_restTop >= 0.0f)
		_restHeight = column.DC.CursorMaxPos.y - column.DC.CursorStartPos.y - _restTop;
	const bool hasScrollbar = _isOverfull;
	_isOverfull = contentHeight > column.InnerRect.GetHeight();
	ImGui::EndChild();
	if (hasScrollbar)
	{
		ImGui::SameLine(0.0f, Scaled(kScrollbarGap));
		RenderScrollbar(column);
	}
	ImGui::PopID();
	ImGui::EndGroup();
}

int SidePanel::Section(const char* title, KeyGroup& keys, uint32_t onMask)
{
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + Scaled(kHeadingInsetLeft));
	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - Scaled(kHeadingInsetRight));
	return Form::Section(title, keys, onMask);
}

void SidePanel::AlignRestToBottom()
{
	const ImGuiWindow& column = *_column;
	const float top = column.DC.CursorPos.y - column.DC.CursorStartPos.y;
	_roomAboveRest = ImMax(std::floor(column.InnerRect.GetHeight() - top - _restHeight), 0.0f);
	_restTop = top + _roomAboveRest;
	ImGui::SetCursorPosY(ImGui::GetCursorPosY() + _roomAboveRest);
}

void SidePanel::RenderScrollbar(ImGuiWindow& column)
{
	const float visible = column.InnerRect.GetHeight();
	const float scrollMax = column.ScrollMax.y;
	double scroll = column.Scroll.y;
	if (_scrollbar.Render(scroll, visible, visible + scrollMax, column.Size.y))
		ImGui::SetScrollY(&column, static_cast<float>(scroll));
	// The wheel scrolls the column wherever it is over the panel
	const float wheel = ImGui::GetIO().MouseWheel;
	if (ImGui::IsItemHovered() && wheel != 0.0f)
	{
		const float step = std::floor(ImMin(kWheelStepLines * ImGui::GetFontSize(), kWheelStepShare * visible));
		ImGui::SetScrollY(&column, ImClamp(column.Scroll.y - wheel * step, 0.0f, scrollMax));
	}
}

} // namespace bevel
