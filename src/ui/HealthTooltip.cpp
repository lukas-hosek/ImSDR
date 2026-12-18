// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/HealthTooltip.hpp"

#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// At 1x scale, from plate P
constexpr float kHealthTooltipWidth = 450.0f;
constexpr float kHealthLabelWidth = 104.0f;
constexpr float kHealthMeterWidth = 100.0f;
constexpr float kHealthPercentWidth = 50.0f;
constexpr float kHealthRowHeight = 20.0f;
constexpr float kHealthHeadingGap = 5.0f;
constexpr float kHealthRuleGapAbove = 6.0f;
constexpr float kHealthRuleGapBelow = 5.0f;

static float ScaledHealthLength(float length) { return std::round(length * bevel::DpiScale()); }

// As an item, so that the window's size takes it in
static void DrawHealthText(ImVec2 position, ImU32 color, const std::string& text)
{
	ImGui::SetCursorScreenPos(position);
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::TextUnformatted(text.c_str());
	ImGui::PopStyleColor();
}

static void DrawHealthTextLeftOf(float right, float top, ImU32 color, const std::string& text)
{
	DrawHealthText(ImVec2(right - ImGui::CalcTextSize(text.c_str()).x, top), color, text);
}

// Its items are placed by hand. This is what tells the window how far they reach, and where the next part starts.
static void EndHealthPart(ImVec2 origin, ImVec2 size)
{
	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(size);
}

// "1.6 ms", "210 ms", "1.2 s": two digits are enough to tell a hiccup from a stall
static std::string FormatGapLength(double seconds)
{
	if (seconds >= 1)
		return std::format("{:.1f} s", seconds);
	const double milliseconds = seconds * 1e3;
	if (milliseconds >= 10)
		return std::format("{:.0f} ms", milliseconds);
	return std::format("{:.1f} ms", milliseconds);
}

HealthTooltip::HealthTooltip() : _popover("health tooltip", kHealthTooltipWidth) {}

std::string HealthTooltip::DescribeGaps(const dsp::QueueHealth& queue)
{
	if (queue.gaps == 0)
		return "0";
	if (queue.gaps == 1)
		return std::format("1 gap, {}", FormatGapLength(queue.longestGap));
	return std::format("{} gaps, longest {}", queue.gaps, FormatGapLength(queue.longestGap));
}

void HealthTooltip::Render(const ImRect& area, ImVec2 anchor, std::span<const ModuleHealth> moduleRows,
	const dsp::QueueHealth& spectrum)
{
	if (!_popover.BeginTooltip(area, bevel::PopoverEdge::Bottom, anchor, bevel::PopoverHint::Centre))
		return;
	ImGui::PushFont(nullptr, bevel::GetStyle().fonts.smallSize);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
	RenderHeading();
	for (const ModuleHealth& module : moduleRows)
		RenderRow(module.label, module.queue, RowKind::Module);

	const ImVec2 ruleOrigin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const float ruleTop = ruleOrigin.y + ScaledHealthLength(kHealthRuleGapAbove);
	bevel::Bevel::DrawEtchedRule(ImGui::GetWindowDrawList(), ruleOrigin.x, ruleOrigin.x + width, ruleTop);
	const float ruleBottom = ruleTop + bevel::Bevel::RuleHeight() + ScaledHealthLength(kHealthRuleGapBelow);
	EndHealthPart(ruleOrigin, ImVec2(width, ruleBottom - ruleOrigin.y));
	RenderRow("Spectrum", spectrum, RowKind::Spectrum);

	ImGui::PopStyleVar();
	ImGui::PopFont();
	_popover.End();
}

void HealthTooltip::RenderHeading() const
{
	const bevel::Style& style = bevel::GetStyle();
	ImGui::PushFont(style.fonts.semiBold, style.fonts.captionSize);
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const float right = origin.x + width;
	const ImU32 color = style.colors.mutedText;
	DrawHealthText(origin, color, "MODULE");
	DrawHealthText(ImVec2(origin.x + ScaledHealthLength(kHealthLabelWidth), origin.y), color, "BUFFER");
	DrawHealthTextLeftOf(right, origin.y, color, "DROPPED");
	const float height = ImGui::GetFontSize() + ScaledHealthLength(kHealthHeadingGap);
	ImGui::PopFont();
	EndHealthPart(origin, ImVec2(width, height));
}

void HealthTooltip::RenderRow(const std::string& label, const dsp::QueueHealth& queue, RowKind kind)
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const float right = origin.x + width;
	const float height = ScaledHealthLength(kHealthRowHeight);
	const float textTop = std::floor(origin.y + (height - ImGui::GetFontSize()) / 2);

	// The spectrum is left out of Buffer and Dropped, so it never warns
	const bool isModule = kind == RowKind::Module;
	const ImU32 color = isModule ? colors.valueText : colors.mutedText;
	const bool isFull = isModule && queue.fill >= 1;
	const bool hasLost = isModule && queue.gaps > 0;

	DrawHealthText(ImVec2(origin.x, textTop), color, label);
	const float meterLeft = origin.x + ScaledHealthLength(kHealthLabelWidth);
	const float meterWidth = ScaledHealthLength(kHealthMeterWidth);
	ImGui::SetCursorScreenPos(
		ImVec2(meterLeft, std::round(origin.y + (height - bevel::Bevel::FieldHeight()) / 2)));
	ImGui::SetNextItemWidth(meterWidth);
	_meter.RenderWithoutPeak(queue.fill, isFull);
	DrawHealthTextLeftOf(meterLeft + meterWidth + ScaledHealthLength(kHealthPercentWidth), textTop,
		isFull ? colors.warn : color, std::format("{:.0f} %", queue.fill * 100));
	const std::string dropped = isModule ? DescribeGaps(queue) : std::format("{} skipped", queue.gaps);
	DrawHealthTextLeftOf(right, textTop, hasLost ? colors.warn : color, dropped);
	EndHealthPart(origin, ImVec2(width, height));
}

} // namespace ui
