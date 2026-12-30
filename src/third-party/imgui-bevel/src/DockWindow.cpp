// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/DockWindow.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Form.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design, inside the frame's edge
constexpr float kHeaderHeight = 30.0f;
constexpr float kHeaderPaddingRight = 5.0f;
constexpr float kContentPaddingX = 10.0f;
constexpr float kContentPaddingTop = 2.0f;
constexpr float kContentPaddingBottom = 12.0f;
// The part of the header that the chevron takes
constexpr float kChevronWidth = 26.0f;
constexpr float kChevronCentre = 15.0f;
constexpr float kChevronThickness = 1.6f;
constexpr float kTitleGap = 8.0f;
// Left and right of a summary that would be cut off otherwise
constexpr float kTightTitleGap = 4.0f;

float Scaled(float px) { return std::round(px * DpiScale()); }

// Points down above open content, and right at the summary in place of hidden content
void DrawChevron(ImDrawList* draw, ImVec2 centre, bool isOpen, ImU32 color)
{
	float scale = DpiScale();
	std::array<ImVec2, 3> points{ImVec2(-3.0f, -1.5f), ImVec2(0.0f, 1.5f), ImVec2(3.0f, -1.5f)};
	for (ImVec2& point : points)
		point = centre + (isOpen ? point : ImVec2(point.y, -point.x)) * scale;
	draw->AddPolyline(points.data(), static_cast<int>(points.size()), color, kChevronThickness * scale);
}

} // namespace

DockWindow::DockWindow(std::string id, std::vector<KeySpec> headerKeys)
	: _id(std::move(id)), _headerKeys("headerkeys", headerKeys), _hasKeys(!headerKeys.empty())
{
}

void DockWindow::SetHeaderKeys(std::vector<KeySpec> headerKeys)
{
	_hasKeys = !headerKeys.empty();
	_headerKeys.SetKeys(std::move(headerKeys));
}

ImVec2 DockWindow::Padding() { return ImVec2(Bevel::EdgeWidth() + Scaled(kContentPaddingX), 0.0f); }

bool DockWindow::Begin(const char* title, const char* summary, bool& isOpen, uint32_t onMask, bool isSelected,
	SummaryTone summaryTone, uint32_t warningMask, uint32_t disabledMask)
{
	// It draws its own frame
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32_BLACK_TRANS);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Padding());
	bool isVisible = ImGui::BeginChild(_id.c_str(), ImVec2(0.0f, 0.0f),
		ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
		ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();

	const ImGuiWindow* window = ImGui::GetCurrentWindow();
	Bevel::DrawPanel(window->DrawList, window->Rect());
	RenderHeader(title, summary, &isOpen, onMask, isSelected, summaryTone, warningMask, disabledMask);
	_isContentShown = isOpen && isVisible;
	if (_isContentShown)
		Form::PushStyle();
	return _isContentShown;
}

void DockWindow::End()
{
	if (_isContentShown)
	{
		EndContent();
		Form::PopStyle();
	}
	ImGui::EndChild();
}

void DockWindow::BeginFlownOut(const char* title, const char* summary, uint32_t onMask, bool isSelected,
	SummaryTone summaryTone, uint32_t warningMask, uint32_t disabledMask)
{
	RenderHeader(title, summary, nullptr, onMask, isSelected, summaryTone, warningMask, disabledMask);
}

void DockWindow::EndFlownOut() { EndContent(); }

void DockWindow::EndContent()
{
	// The last item has already left some space below it
	ImGui::Dummy(ImVec2(0.0f, Scaled(kContentPaddingBottom) + Bevel::EdgeWidth() - ImGui::GetStyle().ItemSpacing.y));
}

void DockWindow::RenderHeader(const char* title, const char* summary, bool* isOpen, uint32_t onMask, bool isSelected,
	SummaryTone summaryTone, uint32_t warningMask, uint32_t disabledMask)
{
	const ImGuiWindow* window = ImGui::GetCurrentWindow();
	float edge = Bevel::EdgeWidth();
	// A popover that is too tall for its area scrolls
	ImVec2 origin(window->Pos.x, window->Pos.y - window->Scroll.y);
	ImRect header(origin + ImVec2(edge, edge),
		origin + ImVec2(window->Size.x - window->ScrollbarSizes.x - edge, edge + Scaled(kHeaderHeight)));
	// The header counts as an item, so that the window is as tall as it even without any content
	ImVec2 contentStart(origin.x + Padding().x, header.Max.y);

	_clickedKey = -1;
	if (_hasKeys)
	{
		detail::ScopedFont font(detail::TextRole::FieldValue);
		float left = header.Max.x - Scaled(kHeaderPaddingRight) - _headerKeys.Width();
		float top = header.Min.y + std::floor((header.GetHeight() - KeyGroup::Height()) * 0.5f);
		ImGui::SetCursorScreenPos(ImVec2(left, top));
		_clickedKey = _headerKeys.Render(onMask, disabledMask, warningMask);
		header.Max.x = left;
	}
	if (isOpen != nullptr)
	{
		ImRect chevron(header.Min, ImVec2(header.Min.x + Scaled(kChevronWidth), header.Max.y));
		RenderChevron(chevron, *isOpen);
		header.Min.x = chevron.Max.x;
	}
	else
		header.Min.x = contentStart.x;
	RenderTitle(header, title, summary, isOpen == nullptr || *isOpen, isSelected, summaryTone);

	ImGui::SetCursorScreenPos(contentStart);
	ImGui::Dummy(ImVec2(0.0f, edge));
	if (isOpen == nullptr || *isOpen)
		ImGui::SetCursorScreenPos(contentStart + ImVec2(0.0f, Scaled(kContentPaddingTop)));
}

void DockWindow::RenderChevron(const ImRect& rect, bool& isOpen)
{
	const Palette& colors = GetStyle().colors;
	ImGuiID id = ImGui::GetID("chevron");
	bool hovered = false;
	if (ImGui::ItemAdd(rect, id))
	{
		bool held = false;
		if (ImGui::ButtonBehavior(rect, id, &hovered, &held))
			isOpen = !isOpen;
	}
	DrawChevron(ImGui::GetWindowDrawList(), ImVec2(rect.Min.x + Scaled(kChevronCentre), rect.GetCenter().y), isOpen,
		hovered ? colors.text : colors.mutedText);
}

void DockWindow::RenderTitle(
	const ImRect& rect, const char* title, const char* summary, bool isOpen, bool isSelected, SummaryTone summaryTone)
{
	const Palette& colors = GetStyle().colors;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	// For selecting the window
	ImGuiID id = ImGui::GetID("header");
	_isHeaderClicked = false;
	if (rect.GetWidth() > 0.0f && ImGui::ItemAdd(rect, id))
	{
		bool hovered = false;
		bool held = false;
		_isHeaderClicked = ImGui::ButtonBehavior(rect, id, &hovered, &held);
	}
	float middle = rect.GetCenter().y;
	float left = rect.Min.x;
	{
		detail::ScopedFont font(detail::TextRole::SectionHeading);
		draw->AddText(ImVec2(left, std::floor(middle - ImGui::GetFontSize() * 0.5f)),
			isSelected ? colors.accentText : colors.mutedText, title);
		left += std::ceil(ImGui::CalcTextSize(title).x);
	}
	// A muted summary stands in for the content. News is shown in either state, upright, in the colour that tells
	// what it is.
	bool isMuted = summaryTone == SummaryTone::Muted;
	if (isOpen && isMuted)
		return;
	detail::ScopedFont font(isMuted ? detail::TextRole::Note : detail::TextRole::Caption);
	const float room = rect.Max.x - left - std::ceil(ImGui::CalcTextSize(summary).x);
	const float gap = std::clamp(std::floor(room * 0.5f), Scaled(kTightTitleGap), Scaled(kTitleGap));
	ImVec2 min(left + gap, std::floor(middle - ImGui::GetFontSize() * 0.5f));
	ImVec2 max(rect.Max.x - gap, rect.Max.y);
	ImU32 color = isMuted ? colors.mutedText : summaryTone == SummaryTone::Accent ? colors.accentText : colors.warn;
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::RenderTextEllipsis(draw, min, max, max.x, summary, nullptr, nullptr);
	ImGui::PopStyleColor();
}

} // namespace bevel
