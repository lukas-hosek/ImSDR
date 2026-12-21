// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Popover.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/DockWindow.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>
#include <cstdio>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr ImVec2 kPadding{14.0f, 12.0f};
// A list's rows reach almost to the frame
constexpr float kListMargin = 3.0f;

// Pushed only while the popup window begins: its background, border and padding
constexpr int kWindowStyleVarCount = 3;
constexpr int kWindowStyleColorCount = 1;

} // namespace

void Popover::Open() { ImGui::OpenPopup(_id.c_str()); }

bool Popover::Begin(const ImRect& key)
{
	_kind = Kind::Popup;
	float rightEdge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	ImVec2 position(rightEdge, key.Max.y + Bevel::PopoverAnchorGap());
	if (!BeginWindow(
			position, ImVec2(1.0f, 0.0f), ImVec2(std::round(_width * DpiScale()), 0.0f), ImGuiWindowFlags_None))
		return false;
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	Bevel::DrawNotch(window->DrawList, key.GetCenter().x, window->Pos.y, NotchDirection::Up);
	return true;
}

bool Popover::Begin(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint)
{
	_kind = Kind::Popup;
	return BeginOnEdge(area, edge, anchor, hint);
}

bool Popover::BeginTooltip(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint)
{
	_kind = Kind::Tooltip;
	return BeginOnEdge(area, edge, anchor, hint);
}

bool Popover::BeginDialog(const ImRect& area)
{
	_kind = Kind::Dialog;
	const ImVec2 size(ImMin(std::round(_width * DpiScale()), area.GetWidth()), ImMin(_height, area.GetHeight()));
	const ImGuiWindowFlags flags = _height <= area.GetHeight() ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
	return BeginWindow(ImFloor(area.GetCenter() - size * 0.5f), ImVec2(0.0f, 0.0f), size, flags);
}

bool Popover::BeginOnEdge(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint)
{
	// Along the edge, and away from it
	bool isSideways = edge == PopoverEdge::Left || edge == PopoverEdge::Right;
	ImGuiAxis along = isSideways ? ImGuiAxis_Y : ImGuiAxis_X;
	ImGuiAxis away = isSideways ? ImGuiAxis_X : ImGuiAxis_Y;
	IM_ASSERT(hint == PopoverHint::Centre || isSideways == (hint == PopoverHint::Top || hint == PopoverHint::Bottom));

	ImVec2 size(ImMin(std::round(_width * DpiScale()), area.GetWidth()), ImMin(_height, area.GetHeight()));
	float margin = Bevel::NotchMargin();
	float start = anchor[along] - size[along] * 0.5f;
	if (hint == PopoverHint::Left || hint == PopoverHint::Top)
		start = anchor[along] + margin - size[along];
	else if (hint == PopoverHint::Right || hint == PopoverHint::Bottom)
		start = anchor[along] - margin;
	ImVec2 position;
	position[along] = std::round(ImClamp(start, area.Min[along], area.Max[along] - size[along]));
	bool isAtStart = edge == PopoverEdge::Left || edge == PopoverEdge::Top;
	position[away] = isAtStart ? area.Min[away] : area.Max[away] - size[away];
	// Otherwise ImGui shows one for a moment whenever the content gets taller
	ImGuiWindowFlags flags = _height <= area.GetHeight() ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
	if (!BeginWindow(position, ImVec2(0.0f, 0.0f), size, flags))
		return false;

	ImRect frame = ImGui::GetCurrentWindow()->Rect();
	ImVec2 notch;
	notch[along] = ImClamp(anchor[along], frame.Min[along] + margin, frame.Max[along] - margin);
	notch[away] = isAtStart ? frame.Min[away] : frame.Max[away];
	NotchDirection direction = isSideways ? (isAtStart ? NotchDirection::Left : NotchDirection::Right)
										  : (isAtStart ? NotchDirection::Up : NotchDirection::Down);
	Bevel::DrawNotch(ImGui::GetWindowDrawList(), notch.x, notch.y, direction);
	return true;
}

bool Popover::BeginWindow(ImVec2 position, ImVec2 pivot, ImVec2 size, ImGuiWindowFlags flags)
{
	ImGui::SetNextWindowPos(position, ImGuiCond_Always, pivot);
	ImGui::SetNextWindowSize(size);

	// The popover draws its own raised frame, so ImGui's background and border stay out of the way. Only while the
	// window begins: tooltips and popups opened inside it keep theirs. The window takes its padding at Begin too.
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
	// A dialog has the border of a window
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Padding());
	_open = BeginImGuiWindow(flags);
	ImGui::PopStyleVar(kWindowStyleVarCount);
	ImGui::PopStyleColor(kWindowStyleColorCount);
	if (!_open)
		return false;

	Bevel::DrawRaisedWindow(*ImGui::GetCurrentWindow());

	// In a text field, Esc cancels the input first
	if (_kind == Kind::Popup && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())
		ImGui::CloseCurrentPopup();
	// Inside the popup: ImGui checks that a window pops the fonts and styles it pushed
	Form::PushStyle();
	return true;
}

ImVec2 Popover::Padding() const
{
	if (_margins == PopoverMargins::DockWindow)
		return DockWindow::Padding();
	// Whole pixels, as ImGui sizes windows in them: otherwise an auto-fitted one may show a scrollbar
	float scale = DpiScale();
	return ImVec2(std::round(kPadding.x * scale), std::round(kPadding.y * scale));
}

bool Popover::BeginImGuiWindow(ImGuiWindowFlags flags) const
{
	constexpr ImGuiWindowFlags kDialogFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
		ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
	switch (_kind)
	{
	case Kind::Tooltip:
		return BeginTooltipWindow(flags);
	case Kind::Dialog:
		return ImGui::BeginPopupModal(_id.c_str(), nullptr, flags | kDialogFlags);
	case Kind::Popup:
		break;
	}
	return ImGui::BeginPopup(_id.c_str(), flags);
}

bool Popover::BeginTooltipWindow(ImGuiWindowFlags flags) const
{
	// Named after the id in the current window's scope, as ImGui names popups, and apart from ImGui's own tooltips
	char name[32];
	std::snprintf(name, sizeof(name), "##PopoverTooltip_%08X", ImGui::GetID(_id.c_str()));
	constexpr ImGuiWindowFlags kTooltipFlags = ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoInputs |
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
		ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
	if (ImGui::Begin(name, nullptr, flags | kTooltipFlags))
		return true;
	// Unlike a popup, a window always needs its End
	ImGui::End();
	return false;
}

void Popover::End()
{
	Form::PopStyle();
	// As ImGui fits a window to its content. It is needed before the next Begin, because the position depends on it.
	const ImGuiWindow* window = ImGui::GetCurrentWindow();
	_height = std::ceil(window->DC.CursorMaxPos.y - window->DC.CursorStartPos.y) + 2.0f * window->WindowPadding.y;
	if (_kind == Kind::Tooltip)
		ImGui::End();
	else
		ImGui::EndPopup();
}

PopoverRow Popover::ListRow(const char* id, float height, bool selected, bool enabled)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	ImVec2 min = ImGui::GetCursorScreenPos();
	PopoverRow result{};
	result.rect = ImRect(min, min + ImVec2(ImGui::GetContentRegionAvail().x, height));
	float margin = std::round(kListMargin * DpiScale());
	ImRect row(window->InnerRect.Min.x + margin, min.y, window->InnerRect.Max.x - margin, min.y + height);

	ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
	ImGui::ItemSize(result.rect);
	ImGui::PopStyleVar();
	ImGuiID itemId = ImGui::GetID(id);
	if (ImGui::ItemAdd(row, itemId))
	{
		bool hovered = false;
		bool held = false;
		if (enabled)
			result.isClicked = ImGui::ButtonBehavior(row, itemId, &hovered, &held);
		Bevel::DrawListRow(window->DrawList, row, selected, hovered, held);
	}
	return result;
}

} // namespace bevel
