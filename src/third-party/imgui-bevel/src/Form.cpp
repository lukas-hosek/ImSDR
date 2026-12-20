// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Form.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Paragraph.hpp"
#include "imgui_bevel/Style.hpp"
#include <cfloat>
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kFramePaddingX = 8.0f;
constexpr ImVec2 kItemSpacing{8.0f, 6.0f};

constexpr float kInfoDiameter = 16.0f;
constexpr float kInfoGap = 8.0f;
constexpr float kUnitGap = 8.0f;
constexpr float kEndKeysGap = 6.0f;
// How far keys may reach into the window's padding before they move. Out of line by so little, they would look like a
// mistake.
constexpr float kKeysOverhang = 4.0f;
constexpr float kLockNoteGap = 6.0f;
constexpr float kCaptionButtonGap = 16.0f;
constexpr float kInfoTextWidth = 240.0f;

constexpr int kStyleVarCount = 2;
constexpr int kStyleColorCount = 1;

void DrawLabel(const char* label)
{
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.valueText);
	ImGui::TextUnformatted(label);
	ImGui::PopStyleColor();
}

} // namespace

void Form::PushStyle()
{
	float scale = DpiScale();
	// A frame as tall as the form's fields, so text aligned to frame padding lines up with them
	float framePaddingY = (Bevel::FieldHeight() - GetStyle().fonts.bodySize * scale) * 0.5f;
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(kFramePaddingX * scale), framePaddingY));
	// Whole pixels, as ImGui sizes windows in them: otherwise the content of one that fits its content may be half a
	// pixel taller, and it shows a scrollbar
	ImGui::PushStyleVar(
		ImGuiStyleVar_ItemSpacing, ImVec2(std::round(kItemSpacing.x * scale), std::round(kItemSpacing.y * scale)));
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.text);
	detail::PushTextFont(detail::TextRole::FormBody);
}

void Form::PopStyle()
{
	ImGui::PopFont();
	ImGui::PopStyleColor(kStyleColorCount);
	ImGui::PopStyleVar(kStyleVarCount);
}

void Form::Section(const char* title)
{
	detail::ScopedFont font(detail::TextRole::SectionHeading);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
	ImGui::TextUnformatted(title);
	ImGui::PopStyleColor();
}

int Form::Section(const char* title, KeyGroup& keys, uint32_t onMask, uint32_t warningMask, uint32_t disabledMask)
{
	const ImGuiContext& context = *ImGui::GetCurrentContext();
	const bool hasWidth = (context.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0;
	const float width = hasWidth ? ImGui::CalcItemWidth() : ImGui::GetContentRegionAvail().x;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	detail::ScopedFont keyFont(detail::TextRole::FieldValue);
	const float height = KeyGroup::Height();
	{
		detail::ScopedFont font(detail::TextRole::SectionHeading);
		ImGui::GetWindowDrawList()->AddText(
			ImVec2(origin.x, std::floor(origin.y + (height - ImGui::GetFontSize()) * 0.5f)),
			GetStyle().colors.mutedText, title);
	}
	// The keys are the row's only item, so that a heading without keys is as tall
	ImGui::SetCursorScreenPos(ImVec2(origin.x + width - keys.Width(), origin.y));
	if (keys.Width() > 0.0f)
		return keys.Render(onMask, disabledMask, warningMask);
	ImGui::Dummy(ImVec2(0.0f, height));
	return -1;
}

void Form::Row(const char* label, float controlColumn, float controlHeight)
{
	float top = ImGui::GetCursorPosY();
	if (*label != '\0')
	{
		// Level with the middle of the control
		float extraHeight = ImMax(0.0f, std::round(controlHeight * DpiScale()) - Bevel::FieldHeight());
		ImGui::SetCursorPosY(top + std::floor(extraHeight * 0.5f));
		ImGui::AlignTextToFramePadding();
		DrawLabel(label);
		ImGui::SameLine(std::round(controlColumn * DpiScale()));
		ImGui::SetCursorPosY(top);
	}
	ImGui::SetNextItemWidth(-FLT_MIN);
}

void Form::Row(const char* label, float controlColumn, const KeyGroup& keysAtEnd)
{
	ImVec2 keysSize;
	{
		detail::ScopedFont font(detail::TextRole::FieldValue);
		keysSize = ImVec2(keysAtEnd.Width(), KeyGroup::Height());
	}
	const float top = ImGui::GetCursorPosY();
	Row(label, controlColumn, keysSize.y / DpiScale());
	// As tall as the keys, also where the row has none
	ImGui::Dummy(ImVec2(0.0f, keysSize.y));
	ImGui::SameLine(0.0f, 0.0f);
	// The line begins where the label does, which may be a little lower
	ImGui::SetCursorPosY(top);
	ImGui::SetNextItemWidth(-(keysSize.x + std::round(kEndKeysGap * DpiScale())));
}

int Form::KeysAtEnd(KeyGroup& keys, uint32_t onMask, uint32_t disabledMask)
{
	const float top = ImGui::GetItemRectMin().y;
	ImGui::SameLine(0.0f, std::round(kEndKeysGap * DpiScale()));
	ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, top));
	detail::ScopedFont font(detail::TextRole::FieldValue);
	return keys.Render(onMask, disabledMask);
}

int Form::KeyRow(const char* label, KeyGroup& keys, uint32_t onMask, float controlColumn, uint32_t disabledMask)
{
	ImVec2 size;
	{
		detail::ScopedFont font(detail::TextRole::FieldValue);
		size = ImVec2(keys.Width(), KeyGroup::Height());
	}
	const float labelLeft = ImGui::GetCursorPosX();
	Row(label, controlColumn, size.y / DpiScale());
	const float missing = size.x - ImGui::GetContentRegionAvail().x;
	if (missing > std::round(kKeysOverhang * DpiScale()))
	{
		const float labelEnd = labelLeft + ImGui::CalcTextSize(label).x + ImGui::GetStyle().ItemSpacing.x;
		const float column = ImGui::GetCursorPosX();
		ImGui::SetCursorPosX(ImMin(column, ImMax(labelEnd, column - missing)));
	}
	detail::ScopedFont font(detail::TextRole::FieldValue);
	return keys.Render(onMask, disabledMask);
}

void Form::TextRow(const char* label, const char* text, float controlColumn)
{
	Row(label, controlColumn);
	ImGui::AlignTextToFramePadding();
	DrawLabel(text);
}

void Form::Info(const char* text)
{
	float scale = DpiScale();
	ImRect control(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
	ImGui::SameLine(0.0f, std::round(kInfoGap * scale));
	// As tall as the control, so that the row stays as it is
	float diameter = std::round(kInfoDiameter * scale);
	ImVec2 origin(ImGui::GetCursorScreenPos().x, control.Min.y);
	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(ImVec2(diameter, control.GetHeight()));
	bool isHovered = ImGui::IsItemHovered();

	const Palette& colors = GetStyle().colors;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	float top = origin.y + std::floor((control.GetHeight() - diameter) * 0.5f);
	ImVec2 center = ImVec2(origin.x, top) + ImVec2(diameter, diameter) * 0.5f;
	float radius = (diameter - 1.0f) * 0.5f;
	draw->AddCircleFilled(center, radius, colors.wellFill);
	// Sunk like a well: the half towards the light lies in the shadow of its edge
	draw->PathArcTo(center, radius, IM_PI * 0.75f, IM_PI * 1.75f);
	draw->PathStroke(colors.wellShadow);
	draw->PathArcTo(center, radius, IM_PI * -0.25f, IM_PI * 0.75f);
	draw->PathStroke(colors.wellHighlight);

	{
		detail::ScopedFont font(detail::TextRole::Note);
		ImVec2 letterSize = ImGui::CalcTextSize("i");
		draw->AddText(ImFloor(center - letterSize * 0.5f), isHovered ? colors.accentText : colors.mutedText, "i");
	}
	if (ImGui::BeginItemTooltip())
	{
		Paragraph(text, kInfoTextWidth * scale);
		ImGui::EndTooltip();
	}
}

bool Form::ButtonRow(const char* note, PushButton& button, bool isDisabled)
{
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
	// Without an italic face the note stays upright
	ImGui::PushFont(GetStyle().fonts.italic, 0.0f);
	ImGui::TextUnformatted(note);
	ImGui::PopFont();
	ImGui::PopStyleColor();
	ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - button.Size().x);
	return button.Render(isDisabled);
}

void Form::Unit(const char* text)
{
	ImRect control(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
	ImGui::SameLine(0.0f, std::round(kUnitGap * DpiScale()));
	detail::ScopedFont font(detail::TextRole::Caption);
	// In the middle of the control, so that the row stays as tall as it is. Text moves down by the offset that the line
	// keeps for text beside framed controls, so that is taken out again.
	float top = std::floor(control.GetCenter().y - ImGui::GetFontSize() * 0.5f);
	top -= ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
	ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, top));
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
	ImGui::TextUnformatted(text);
	ImGui::PopStyleColor();
}

void Form::Caption(const char* text)
{
	detail::ScopedFont font(detail::TextRole::Caption);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
	Paragraph(text, ImGui::GetContentRegionAvail().x);
	ImGui::PopStyleColor();
}

bool Form::CaptionRow(const char* text, PushButton& button)
{
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const ImVec2 buttonSize = button.Size();
	const float textWidth = width - buttonSize.x - std::round(kCaptionButtonGap * DpiScale());
	float height = buttonSize.y;
	{
		detail::ScopedFont font(detail::TextRole::Caption);
		const float textHeight = ParagraphSize(text, textWidth).y;
		height = ImMax(height, textHeight);
		ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + std::floor((height - textHeight) * 0.5f)));
		ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.mutedText);
		Paragraph(text, textWidth);
		ImGui::PopStyleColor();
	}
	ImGui::SetCursorScreenPos(origin + ImVec2(width - buttonSize.x, std::floor((height - buttonSize.y) * 0.5f)));
	const bool isClicked = button.Render();
	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(ImVec2(width, height));
	return isClicked;
}

void Form::LockNote(const char* text)
{
	{
		detail::ScopedFont font(detail::TextRole::Caption);
		ImVec2 origin = ImGui::GetCursorScreenPos();
		// As tall as the first line of the text
		ImVec2 size(Bevel::PadlockSize(), ParagraphSize("").y);
		ImGui::Dummy(size);
		Bevel::DrawPadlock(ImGui::GetWindowDrawList(), ImFloor(origin + size * 0.5f), GetStyle().colors.valueText);
	}
	ImGui::SameLine(0.0f, std::round(kLockNoteGap * DpiScale()));
	Caption(text);
}

void Form::Rule(float margin)
{
	ImVec2 start = ImGui::GetCursorScreenPos();
	float width = ImGui::GetContentRegionAvail().x;
	float scaledMargin = std::round(margin * DpiScale());
	Bevel::DrawEtchedRule(ImGui::GetWindowDrawList(), start.x, start.x + width, start.y + scaledMargin);
	ImGui::Dummy(ImVec2(width, Bevel::RuleHeight() + 2.0f * scaledMargin));
}

} // namespace bevel
