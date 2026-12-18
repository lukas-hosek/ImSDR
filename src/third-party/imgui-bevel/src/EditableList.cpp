// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/EditableList.hpp"
#include "ScopedFont.hpp"
#include "TextBuffer.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Paragraph.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>
#include <string_view>
#include <utility>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kRowHeight = 22.0f;
// Between each two of the columns, and in front of the cross
constexpr float kColumnGap = 8.0f;
constexpr float kNoteMargin = 10.0f;
constexpr float kTagMargin = 6.0f;
constexpr float kCrossSize = 16.0f;
constexpr float kCrossMargin = 6.0f;
constexpr float kCrossReach = 2.5f;
constexpr float kCrossWidth = 1.5f;
constexpr float kFieldHeight = 20.0f;
constexpr float kFieldPadding = 5.0f;
constexpr float kRounding = 3.0f;
// Of a cross whose row isn't hovered
constexpr float kRestingAlpha = 0.5f;

float Scaled(float size) { return std::round(size * DpiScale()); }

float CentredTop(const ImRect& rect) { return std::floor(rect.GetCenter().y - ImGui::GetFontSize() * 0.5f); }

// Ends with an ellipsis where it is too long
void DrawName(const ImRect& rect, ImU32 color, const std::string& name)
{
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	const char* end = name.c_str() + name.size();
	ImVec2 min(rect.Min.x, CentredTop(rect));
	ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), min, rect.Max, rect.Max.x, name.c_str(), end, nullptr);
	ImGui::PopStyleColor();
}

// Through ImGui, unlike a draw list's AddText, so that its logging has the whole row
void DrawCell(const ImRect& row, float left, ImU32 color, const std::string& text)
{
	const char* end = text.c_str() + text.size();
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::RenderText(ImVec2(left, CentredTop(row)), text.c_str(), end, false);
	ImGui::PopStyleColor();
}

// Left out where the name leaves no room
void DrawTag(const ImRect& rect, ImU32 color, const EditableRow& row)
{
	float left = rect.Min.x + ImGui::CalcTextSize(row.name.c_str()).x + Scaled(kTagMargin);
	detail::ScopedFont font(detail::TextRole::Note);
	if (left + ImGui::CalcTextSize(row.tag.c_str()).x <= rect.Max.x)
		DrawCell(rect, left, color, row.tag);
}

void DrawRemoveCross(const ImRect& rect, bool hovered, bool rowHovered)
{
	const Palette& colors = GetStyle().colors;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	if (hovered)
		draw->AddRectFilled(rect.Min, rect.Max, colors.keyFace, Scaled(kRounding));
	ImU32 color = hovered ? colors.text : WithAlpha(colors.mutedText, rowHovered ? 1.0f : kRestingAlpha);
	ImVec2 centre = rect.GetCenter();
	float reach = kCrossReach * DpiScale();
	float width = kCrossWidth * DpiScale();
	draw->AddLine(centre - ImVec2(reach, reach), centre + ImVec2(reach, reach), color, width);
	draw->AddLine(centre + ImVec2(reach, -reach), centre + ImVec2(-reach, reach), color, width);
}

std::string_view Trimmed(std::string_view text)
{
	constexpr std::string_view spaces = " \t";
	size_t first = text.find_first_not_of(spaces);
	if (first == std::string_view::npos)
		return {};
	return text.substr(first, text.find_last_not_of(spaces) + 1 - first);
}

} // namespace

void EditableList::StartRenaming(size_t row)
{
	_marked = row;
	_renaming = Renaming{.row = row};
}

std::optional<EditableListAction> EditableList::FinishRenaming()
{
	std::optional<Renaming> finished = std::exchange(_renaming, std::nullopt);
	std::string_view name = Trimmed(_typedName.data());
	if (!finished || !finished->hasField || name.empty() || name == _oldName)
		return std::nullopt;
	return EditableListAction{EditableListAction::Kind::Rename, finished->row, std::string(name)};
}

std::optional<EditableListAction> EditableList::Render(std::span<const EditableRow> rows)
{
	if (_renaming && _renaming->row >= rows.size())
		_renaming.reset();
	detail::ScopedFont font(detail::TextRole::FieldValue);
	ImGui::PushID(_id.c_str());
	std::optional<EditableListAction> action;
	for (size_t index = 0; index < rows.size(); ++index)
	{
		ImGui::PushID(static_cast<int>(index));
		if (std::optional<EditableListAction> rowAction = RenderRow(index, rows[index]))
			action = std::move(rowAction);
		ImGui::PopID();
	}
	ImGui::PopID();
	// The rows have no space between them, but the list has the usual one below it
	if (!rows.empty())
		ImGui::Dummy(ImVec2(0.0f, 0.0f));
	if (action && action->kind == EditableListAction::Kind::Remove && _marked)
	{
		if (*_marked == action->row)
			_marked.reset();
		else if (*_marked > action->row)
			--*_marked;
	}
	return action;
}

std::optional<EditableListAction> EditableList::RenderRow(size_t index, const EditableRow& row)
{
	using Kind = EditableListAction::Kind;
	ImVec2 origin = ImGui::GetCursorScreenPos();
	float height = Scaled(kRowHeight);
	float right = origin.x + ImGui::GetContentRegionAvail().x;
	ImVec2 crossSize(Scaled(kCrossSize), Scaled(kCrossSize));
	ImVec2 crossMin(right - crossSize.x, std::floor(origin.y + (height - crossSize.y) * 0.5f));
	ImRect cross(crossMin, crossMin + crossSize);
	// Before the row, which would take the click
	bool crossHovered = false;
	bool crossHeld = false;
	ImGuiID crossId = ImGui::GetID("remove");
	bool isRemoved = row.editable && ImGui::ItemAdd(cross, crossId) &&
		ImGui::ButtonBehavior(cross, crossId, &crossHovered, &crossHeld);

	bool isRenamed = _renaming && _renaming->row == index;
	PopoverRow listRow = Popover::ListRow("row", height, _marked == index, row.enabled && !isRenamed);
	bool rowHovered = ImGui::IsItemHovered() && !crossHovered;
	ImVec2 next = ImGui::GetCursorScreenPos();

	// From the right end, as the name gets what is left
	const Palette& colors = GetStyle().colors;
	auto textColor = [&](ImU32 color)
	{
		return row.enabled ? color : colors.sliderTick;
	};
	const ImRect& rect = listRow.rect;
	if (row.editable)
		DrawRemoveCross(cross, crossHovered, rowHovered);
	float gap = Scaled(kColumnGap);
	float x = cross.Min.x - Scaled(kCrossMargin) - gap;
	if (_columns.note > 0.0f)
	{
		x -= Scaled(_columns.note);
		detail::ScopedFont font(detail::TextRole::Caption);
		DrawCell(rect, x + Scaled(kNoteMargin), textColor(colors.mutedText), row.note);
		x -= gap;
	}
	if (_columns.value > 0.0f)
	{
		float width = ImGui::CalcTextSize(row.value.c_str()).x;
		DrawCell(rect, std::round(x - width), textColor(colors.valueText), row.value);
		x -= Scaled(_columns.value) + gap;
	}
	float left = rect.Min.x;
	if (_columns.key > 0.0f)
	{
		DrawCell(rect, left, textColor(colors.valueText), row.key);
		left += Scaled(_columns.key) + gap;
	}
	ImRect name(left, rect.Min.y, x, rect.Max.y);
	std::optional<EditableListAction> action;
	if (isRenamed)
	{
		if (RenderNameField(name, row.name))
			action = FinishRenaming();
		ImGui::SetCursorScreenPos(next);
	}
	else
	{
		DrawName(name, textColor(colors.text), row.name);
		DrawTag(name, textColor(colors.mutedText), row);
		if (rowHovered && !row.tooltip.empty())
			Tooltip(row.tooltip.c_str());
		if (listRow.isClicked)
		{
			_marked = index;
			action = EditableListAction{Kind::Click, index};
		}
		if (row.editable && rowHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			// The first click has picked the row already
			action = FinishRenaming();
			StartRenaming(index);
		}
	}
	if (isRemoved)
		action = EditableListAction{Kind::Remove, index};
	return action;
}

bool EditableList::RenderNameField(const ImRect& rect, const std::string& name)
{
	const Palette& colors = GetStyle().colors;
	float height = Scaled(kFieldHeight);
	ImVec2 min(rect.Min.x, std::floor(rect.GetCenter().y - height * 0.5f));
	ImRect field(min, ImVec2(rect.Max.x, min.y + height));
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(field.Min, field.Max, colors.wellFill, Scaled(kRounding));
	float edge = Bevel::EdgeWidth();
	draw->AddRect(field.Min, field.Max, colors.accentText, Scaled(kRounding), ImDrawFlags_None, edge);

	bool isNew = !_renaming->hasField;
	if (isNew)
	{
		detail::CopyToBuffer(name, _typedName);
		_oldName = _typedName.data();
		ImGui::SetKeyboardFocusHere();
	}
	ImGui::SetCursorScreenPos(field.Min);
	ImVec2 padding(Scaled(kFieldPadding), (height - ImGui::GetFontSize()) * 0.5f);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS);
	ImGui::PushStyleColor(ImGuiCol_Text, colors.text);
	ImGui::SetNextItemWidth(field.GetWidth());
	ImGui::InputText("##name", _typedName.data(), _typedName.size(), ImGuiInputTextFlags_AutoSelectAll);
	// Not before the focus has arrived, which takes a frame
	if (ImGui::IsItemActive())
		_renaming->hasField = true;
	bool isDone = ImGui::IsItemDeactivated();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(2);
	return isDone;
}

} // namespace bevel
