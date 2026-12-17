// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/ThemePicker.hpp"
#include "ScopedFont.hpp"
#include "ScopedPalette.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace bevel
{

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

// Layout in px at 1x scale, from the design
// The icon was drawn for a 23 px key (a 15 px toolbar font) and scales with the key
constexpr float kIconDesignKeySide = 23.0f;
constexpr float kIconDiameter = 11.2f;
constexpr float kIconStroke = 1.6f;
// The list: its minimum width; its padding inside the outline, across and down
constexpr float kListMinWidth = 168.0f;
constexpr ImVec2 kListPadding{4.0f, 9.0f};
// A row: its height, the padding either side of it, and the gap between the sample and the name
constexpr float kRowHeight = 31.0f;
constexpr float kRowPadding = 4.0f;
constexpr float kSampleNameGap = 8.0f;
// The sample: a trough this tall, its key inset like a KeyGroup's, its label padded inside the key's edge
constexpr float kSampleHeight = 23.0f;
constexpr float kSampleTroughPadding = 2.0f;
constexpr float kSampleLabelPadding = 7.0f;
constexpr const char* kSampleLabel = "Aa";
// The notch stays clear of the list's rounded corner, even under a small key
constexpr float kNotchCornerClearance = 13.0f;

// Pushed only while the popup window begins: its background, border and padding
constexpr int kWindowStyleVarCount = 2;
constexpr int kWindowStyleColorCount = 1;

float Scaled(float px) { return std::round(px * DpiScale()); }

} // namespace

ThemePicker::ThemePicker(std::string id) : _id(std::move(id)), _key(_id + "##key", {{"theme", PaintContrastIcon}}) {}

void ThemePicker::PaintContrastIcon(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	float keyScale = key.GetHeight() / (kIconDesignKeySide * DpiScale());
	float radius = 0.5f * kIconDiameter * DpiScale() * keyScale;
	float stroke = std::max(1.0f, kIconStroke * DpiScale() * keyScale);
	ImVec2 centre = key.GetCenter();
	// Angles run clockwise from +x on screen (y points down): bottom, left, top fills the left half
	draw->PathArcTo(centre, radius, 0.5f * kPi, 1.5f * kPi);
	draw->PathFillConvex(color);
	draw->AddCircle(centre, radius, color, 0, stroke);
}

int ThemePicker::Render(size_t current)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return -1;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	bool open = ImGui::IsPopupOpen(_id.c_str());
	// Latched on while its list is open
	if (_key.Render(open ? 1u : 0u) == 0 && !open)
		ImGui::OpenPopup(_id.c_str());

	return RenderList(origin.x + _key.Width(), _key.KeyRect(0), current);
}

int ThemePicker::RenderList(float troughRight, const ImRect& key, size_t current)
{
	std::span<const Theme> themes = Themes();
	ImVec2 size(ListWidth(), ListHeight());
	float gap = Bevel::PopoverAnchorGap();
	// Under the key, as a popover hangs; over it when the viewport has no room below
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	bool below = key.Max.y + gap + size.y <= viewport->WorkPos.y + viewport->WorkSize.y;
	// Its right edge on the trough's, as the design lines it up with the toolbar's end
	ImVec2 anchor(troughRight, below ? key.Max.y + gap : key.Min.y - gap);
	ImGui::SetNextWindowPos(anchor, ImGuiCond_Always, ImVec2(1.0f, below ? 0.0f : 1.0f));
	ImGui::SetNextWindowSize(size);

	// The list draws its own raised frame, so ImGui's background and border stay out of the way
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Scaled(kListPadding.x), Scaled(kListPadding.y)));
	bool open = ImGui::BeginPopup(_id.c_str(), ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleVar(kWindowStyleVarCount);
	ImGui::PopStyleColor(kWindowStyleColorCount);
	if (!open)
		return -1;

	ImGuiWindow* list = ImGui::GetCurrentWindow();
	ImDrawList* draw = list->DrawList;
	ImRect frame = list->Rect();
	Bevel::DrawRaised(draw, frame);
	float notchX = std::min(key.GetCenter().x, frame.Max.x - Scaled(kNotchCornerClearance));
	Bevel::DrawNotch(
		draw, notchX, below ? frame.Min.y : frame.Max.y, below ? NotchDirection::Up : NotchDirection::Down);

	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
		ImGui::CloseCurrentPopup();

	const Palette& colors = GetStyle().colors;
	float rowHeight = Scaled(kRowHeight);
	float rowPadding = Scaled(kRowPadding);
	float sampleTop = std::round((rowHeight - Scaled(kSampleHeight)) * 0.5f);
	float nameLeft = rowPadding + SampleWidth() + Scaled(kSampleNameGap);
	int picked = -1;
	for (size_t index = 0; index < themes.size(); ++index)
	{
		ImVec2 rowMin = ImGui::GetCursorScreenPos();
		ImRect row(rowMin, ImVec2(frame.Max.x - Scaled(kListPadding.x), rowMin.y + rowHeight));
		// Rows abut, so each is placed by hand rather than laid out with item spacing between them
		ImGui::SetCursorScreenPos(ImVec2(rowMin.x, row.Max.y));
		ImGuiID id = ImGui::GetID(static_cast<int>(index));
		if (!ImGui::ItemAdd(row, id))
			continue;

		bool hovered = false;
		bool held = false;
		if (ImGui::ButtonBehavior(row, id, &hovered, &held))
		{
			picked = static_cast<int>(index);
			ImGui::CloseCurrentPopup();
		}
		if (index == current)
			draw->AddRectFilled(row.Min, row.Max, WithAlpha(colors.accent, kListSelectedAlpha));
		if (held && hovered)
			draw->AddRectFilled(row.Min, row.Max, WithAlpha(colors.accent, kListActiveAlpha));
		else if (hovered)
			draw->AddRectFilled(row.Min, row.Max, WithAlpha(colors.listHoverTint, kListHoveredAlpha));

		DrawSample(draw, ImVec2(row.Min.x + rowPadding, row.Min.y + sampleTop), themes[index]);
		detail::ScopedFont font(detail::TextRole::FieldValue);
		float nameTop = std::floor(row.GetCenter().y - ImGui::GetFontSize() * 0.5f);
		draw->AddText(ImVec2(row.Min.x + nameLeft, nameTop), colors.text, themes[index].name.c_str());
	}
	// Layout after a cursor moved by hand must end with an item, so ImGui counts the rows into the content size
	ImGui::Dummy(ImVec2(0.0f, 0.0f));
	ImGui::EndPopup();
	return picked;
}

float ThemePicker::SampleWidth()
{
	detail::ScopedFont font(detail::TextRole::KeySample);
	float keyWidth = std::round(ImGui::CalcTextSize(kSampleLabel).x) + 2.0f * Scaled(kSampleLabelPadding);
	return keyWidth + 2.0f * Scaled(kSampleTroughPadding);
}

float ThemePicker::ListWidth()
{
	float widestName = 0.0f;
	{
		detail::ScopedFont font(detail::TextRole::FieldValue);
		for (const Theme& theme : Themes())
			widestName = std::max(widestName, ImGui::CalcTextSize(theme.name.c_str()).x);
	}
	float content = 2.0f * Scaled(kRowPadding) + SampleWidth() + Scaled(kSampleNameGap) + std::ceil(widestName);
	return std::max(Scaled(kListMinWidth), content + 2.0f * Scaled(kListPadding.x));
}

float ThemePicker::ListHeight()
{
	return 2.0f * Scaled(kListPadding.y) + Scaled(kRowHeight) * static_cast<float>(Themes().size());
}

void ThemePicker::DrawSample(ImDrawList* draw, ImVec2 origin, const Theme& theme)
{
	detail::ScopedPalette palette(theme.palette);
	detail::ScopedFont font(detail::TextRole::KeySample);
	float padding = Scaled(kSampleTroughPadding);
	ImRect trough(origin, origin + ImVec2(SampleWidth(), Scaled(kSampleHeight)));
	ImRect key(trough.Min + ImVec2(padding, padding), trough.Max - ImVec2(padding, padding));
	Bevel::DrawWell(draw, trough, WellKind::Trough);
	Bevel::DrawKey(draw, key, KeyLook::On, false);

	ImVec2 textSize = ImGui::CalcTextSize(kSampleLabel);
	ImVec2 textPos = ImFloor(key.Min + (key.GetSize() - textSize) * 0.5f + Bevel::ContentOffset(KeyLook::On));
	draw->AddText(textPos, Bevel::KeyTextColor(KeyLook::On), kSampleLabel);
}

} // namespace bevel
