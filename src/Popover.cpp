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
// Between the anchor key's bottom and the popover's top, room for the notch
constexpr float kAnchorGap = 9.0f;
constexpr float kNotchSize = 6.0f;
constexpr ImVec2 kPadding{14.0f, 12.0f};
constexpr float kFramePaddingX = 8.0f;
constexpr ImVec2 kItemSpacing{8.0f, 6.0f};
// The controls start here, right of the labels
constexpr float kControlColumn = 138.0f;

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

bool Popover::Begin(const ImRect& anchor)
{
	float scale = DpiScale();
	float rightEdge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	ImGui::SetNextWindowPos(
		ImVec2(rightEdge, anchor.Max.y + std::round(kAnchorGap * scale)), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
	ImGui::SetNextWindowSize(ImVec2(std::round(_width * scale), 0.0f));

	// The popover draws its own raised frame, so ImGui's background and border stay out of the way. Only while the
	// window begins: tooltips and popups opened inside it keep theirs. The window takes its padding at Begin too.
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ScaledPixels(kPadding, scale));
	_open = ImGui::BeginPopup(_id.c_str());
	ImGui::PopStyleVar(kWindowStyleVarCount);
	ImGui::PopStyleColor(kWindowStyleColorCount);
	if (!_open)
		return false;

	ImGuiWindow* window = ImGui::GetCurrentWindow();
	Bevel::DrawRaised(window->DrawList, window->Rect());
	DrawNotch(window->DrawList, anchor.GetCenter().x, window->Pos.y);

	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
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

void Popover::DrawNotch(ImDrawList* draw, float centreX, float top)
{
	float notch = std::round(kNotchSize * DpiScale());
	float edge = Bevel::EdgeWidth();
	float x = std::round(centreX);
	// The fill covers the frame's top edges under the notch's base, so the notch reads as part of the panel
	float base = top + 2.0f * edge;
	draw->PushClipRectFullScreen();
	draw->AddTriangleFilled(ImVec2(x - notch - 2.0f * edge, base), ImVec2(x, top - notch),
		ImVec2(x + notch + 2.0f * edge, base), GetStyle().colors.popoverBg);
	ImU32 outline = GetStyle().colors.outline;
	draw->AddLine(ImVec2(x - notch, top), ImVec2(x, top - notch), outline, edge);
	draw->AddLine(ImVec2(x, top - notch), ImVec2(x + notch, top), outline, edge);
	draw->PopClipRect();
}

void Popover::Section(const char* title)
{
	detail::ScopedFont font(detail::TextRole::SectionHeading);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
	ImGui::TextUnformatted(title);
	ImGui::PopStyleColor();
}

void Popover::Row(const char* label)
{
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.valueText);
	ImGui::TextUnformatted(label);
	ImGui::PopStyleColor();
	ImGui::SameLine(std::round(kControlColumn * DpiScale()));
	ImGui::SetNextItemWidth(-FLT_MIN);
}

void Popover::Rule()
{
	ImVec2 start = ImGui::GetCursorScreenPos();
	float width = ImGui::GetContentRegionAvail().x;
	Bevel::DrawEtchedRule(ImGui::GetWindowDrawList(), start.x, start.x + width, start.y);
	ImGui::Dummy(ImVec2(width, Bevel::RuleHeight()));
}

} // namespace bevel
