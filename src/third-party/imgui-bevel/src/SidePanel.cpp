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
constexpr float kScrollbarWidth = 12.0f;
constexpr float kScrollbarGap = 4.0f;
// Between the trough and the thumb, as around a key in a trough
constexpr float kThumbInset = 2.0f;
constexpr float kThumbMinLength = 20.0f;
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
	const float scrollbarRoom = _isOverfull ? Scaled(kScrollbarWidth) + Scaled(kScrollbarGap) : 0.0f;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	_scrollbar = ImRect(origin.x + size.x - Scaled(kScrollbarWidth), origin.y, origin.x + size.x, origin.y + size.y);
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
		RenderScrollbar(column, _scrollbar);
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

void SidePanel::RenderScrollbar(ImGuiWindow& column, const ImRect& track)
{
	ImGui::ItemSize(track);
	const ImGuiID id = ImGui::GetID("scrollbar");
	if (!ImGui::ItemAdd(track, id))
		return;

	const float inset = Scaled(kThumbInset);
	const ImRect inside(track.Min + ImVec2(inset, inset), track.Max - ImVec2(inset, inset));
	const float visible = column.InnerRect.GetHeight();
	const float scrollMax = column.ScrollMax.y;
	const float thumbLength =
		ImClamp(inside.GetHeight() * visible / (visible + scrollMax), Scaled(kThumbMinLength), inside.GetHeight());
	const float travel = inside.GetHeight() - thumbLength;
	float thumbTop = inside.Min.y + (scrollMax > 0.0f ? travel * column.Scroll.y / scrollMax : 0.0f);

	bool hovered = false;
	bool held = false;
	const bool pressed = ImGui::ButtonBehavior(track, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
	const float mouseY = ImGui::GetIO().MousePos.y;
	// A click beside the thumb brings the thumb's middle there
	if (pressed)
	{
		const bool isOnThumb = mouseY >= thumbTop && mouseY < thumbTop + thumbLength;
		_grabOffset = isOnThumb ? mouseY - thumbTop : thumbLength * 0.5f;
	}
	if (held && travel > 0.0f)
	{
		thumbTop = ImClamp(mouseY - _grabOffset, inside.Min.y, inside.Min.y + travel);
		ImGui::SetScrollY(&column, (thumbTop - inside.Min.y) / travel * scrollMax);
	}
	// The wheel scrolls the column wherever it is over the panel
	const float wheel = ImGui::GetIO().MouseWheel;
	if (hovered && wheel != 0.0f)
	{
		const float step = std::floor(ImMin(kWheelStepLines * ImGui::GetFontSize(), kWheelStepShare * visible));
		ImGui::SetScrollY(&column, ImClamp(column.Scroll.y - wheel * step, 0.0f, scrollMax));
	}

	ImDrawList* draw = ImGui::GetWindowDrawList();
	Bevel::DrawWell(draw, track, WellKind::Trough);
	const ImRect thumb(inside.Min.x, thumbTop, inside.Max.x, thumbTop + thumbLength);
	const bool isThumbHovered = hovered && mouseY >= thumb.Min.y && mouseY < thumb.Max.y;
	Bevel::DrawKey(draw, thumb, Bevel::LookOf(false, isThumbHovered || held, false, false), false);
}

} // namespace bevel
