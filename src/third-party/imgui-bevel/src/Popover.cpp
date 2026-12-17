// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Popover.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <cfloat>
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr ImVec2 kPadding{14.0f, 12.0f};
constexpr float kFramePaddingX = 8.0f;
constexpr ImVec2 kItemSpacing{8.0f, 6.0f};
// A list's rows reach almost to the frame
constexpr float kListMargin = 3.0f;

// Pushed only while the popup window begins: its background, border and padding
constexpr int kWindowStyleVarCount = 2;
constexpr int kWindowStyleColorCount = 1;
// Pushed inside the popup for its content: frame padding, item spacing and the text colour
constexpr int kContentStyleVarCount = 2;
constexpr int kContentStyleColorCount = 1;

// Scaled to whole pixels. ImGui sizes windows in whole pixels, so fractional padding and spacing (at a 1.6 scale, say)
// leave the content of an auto-fitted window half a pixel taller than the window, which then shows a scrollbar.
ImVec2 ScaledPixels(ImVec2 size, float scale) { return ImVec2(std::round(size.x * scale), std::round(size.y * scale)); }

} // namespace

void Popover::Open() { ImGui::OpenPopup(_id.c_str()); }

bool Popover::Begin(const ImRect& key)
{
	float rightEdge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	ImVec2 position(rightEdge, key.Max.y + Bevel::PopoverAnchorGap());
	if (!BeginWindow(position, ImVec2(1.0f, 0.0f), ImVec2(std::round(_width * DpiScale()), 0.0f),
			ImGuiWindowFlags_None))
		return false;
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	Bevel::DrawNotch(window->DrawList, key.GetCenter().x, window->Pos.y, NotchDirection::Up);
	return true;
}

bool Popover::Begin(const ImRect& area, PopoverEdge edge, ImVec2 anchor, PopoverHint hint)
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
	float scale = DpiScale();
	ImGui::SetNextWindowPos(position, ImGuiCond_Always, pivot);
	ImGui::SetNextWindowSize(size);

	// The popover draws its own raised frame, so ImGui's background and border stay out of the way. Only while the
	// window begins: tooltips and popups opened inside it keep theirs. The window takes its padding at Begin too.
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ScaledPixels(kPadding, scale));
	_open = ImGui::BeginPopup(_id.c_str(), flags);
	ImGui::PopStyleVar(kWindowStyleVarCount);
	ImGui::PopStyleColor(kWindowStyleColorCount);
	if (!_open)
		return false;

	ImGuiWindow* window = ImGui::GetCurrentWindow();
	Bevel::DrawRaised(window->DrawList, window->Rect());

	// In a text field, Esc cancels the input first
	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())
		ImGui::CloseCurrentPopup();
	// The form's frame padding is measured for the body font, so the popover sets it rather than inherit the caller's.
	// Inside the popup, as is the content style: ImGui checks that a window pops the fonts and styles it pushed.
	PushContentStyle(scale);
	detail::PushTextFont(detail::TextRole::PopoverBody);
	return true;
}

void Popover::End()
{
	ImGui::PopFont();
	PopContentStyle();
	// As ImGui fits a window to its content. It is needed before the next Begin, because the position depends on it.
	const ImGuiWindow* window = ImGui::GetCurrentWindow();
	_height = std::ceil(window->DC.CursorMaxPos.y - window->DC.CursorStartPos.y) + 2.0f * window->WindowPadding.y;
	ImGui::EndPopup();
}

void Popover::PushContentStyle(float scale)
{
	// A frame as tall as the form's fields, so text aligned to frame padding lines up with them
	float framePaddingY = (Bevel::FieldHeight() - GetStyle().fonts.bodySize * scale) * 0.5f;
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(kFramePaddingX * scale), framePaddingY));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ScaledPixels(kItemSpacing, scale));
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.text);
}

void Popover::PopContentStyle()
{
	ImGui::PopStyleColor(kContentStyleColorCount);
	ImGui::PopStyleVar(kContentStyleVarCount);
}

void Popover::Section(const char* title)
{
	detail::ScopedFont font(detail::TextRole::SectionHeading);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
	ImGui::TextUnformatted(title);
	ImGui::PopStyleColor();
}

void Popover::Row(const char* label, float controlColumn, float controlHeight)
{
	// Level with the middle of the control
	float top = ImGui::GetCursorPosY();
	float extraHeight = ImMax(0.0f, std::round(controlHeight * DpiScale()) - Bevel::FieldHeight());
	ImGui::SetCursorPosY(top + std::floor(extraHeight * 0.5f));
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.valueText);
	ImGui::TextUnformatted(label);
	ImGui::PopStyleColor();
	ImGui::SameLine(std::round(controlColumn * DpiScale()));
	ImGui::SetCursorPosY(top);
	ImGui::SetNextItemWidth(-FLT_MIN);
}

void Popover::Rule()
{
	ImVec2 start = ImGui::GetCursorScreenPos();
	float width = ImGui::GetContentRegionAvail().x;
	Bevel::DrawEtchedRule(ImGui::GetWindowDrawList(), start.x, start.x + width, start.y);
	ImGui::Dummy(ImVec2(width, Bevel::RuleHeight()));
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
