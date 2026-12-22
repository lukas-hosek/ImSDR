// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/HealthTooltip.hpp"

#include "ui/Drawing.hpp"

#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// At 1x scale, from the plate StatusTooltip. Wide enough for "Baseband player" and for a hundred gaps, which it
// doesn't show
constexpr float kHealthTooltipWidth = 480.0f;
constexpr float kHealthLabelWidth = 120.0f;
constexpr float kHealthMeterWidth = 100.0f;
constexpr float kHealthPercentWidth = 50.0f;
constexpr float kHealthRowHeight = 20.0f;
constexpr float kHealthHeadingGap = 5.0f;
constexpr float kHealthRuleGapAbove = 6.0f;
constexpr float kHealthRuleGapBelow = 5.0f;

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
	const float ruleTop = ruleOrigin.y + Scaled(kHealthRuleGapAbove);
	bevel::Bevel::DrawEtchedRule(ImGui::GetWindowDrawList(), ruleOrigin.x, ruleOrigin.x + width, ruleTop);
	const float ruleBottom = ruleTop + bevel::Bevel::RuleHeight() + Scaled(kHealthRuleGapBelow);
	EndPlacedItems(ruleOrigin, ImVec2(width, ruleBottom - ruleOrigin.y));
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
	TextAt(origin, color, "MODULE");
	TextAt(ImVec2(origin.x + Scaled(kHealthLabelWidth), origin.y), color, "BUFFER");
	TextLeftOf(right, origin.y, color, "DROPPED");
	const float height = ImGui::GetFontSize() + Scaled(kHealthHeadingGap);
	ImGui::PopFont();
	EndPlacedItems(origin, ImVec2(width, height));
}

void HealthTooltip::RenderRow(const std::string& label, const dsp::QueueHealth& queue, RowKind kind)
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const float right = origin.x + width;
	const float height = Scaled(kHealthRowHeight);
	const float textTop = std::floor(origin.y + (height - ImGui::GetFontSize()) / 2);

	// The spectrum is left out of Buffer and Dropped, so it never warns
	const bool isModule = kind == RowKind::Module;
	const ImU32 color = isModule ? colors.valueText : colors.mutedText;
	const bool isFull = isModule && queue.fill >= 1;
	const bool hasLost = isModule && queue.gaps > 0;

	TextAt(ImVec2(origin.x, textTop), color, label);
	const float meterLeft = origin.x + Scaled(kHealthLabelWidth);
	const float meterWidth = Scaled(kHealthMeterWidth);
	ImGui::SetCursorScreenPos(
		ImVec2(meterLeft, std::round(origin.y + (height - bevel::Bevel::FieldHeight()) / 2)));
	ImGui::SetNextItemWidth(meterWidth);
	_meter.RenderWithoutPeak(queue.fill, isFull);
	TextLeftOf(meterLeft + meterWidth + Scaled(kHealthPercentWidth), textTop,
		isFull ? colors.warn : color, std::format("{:.0f} %", queue.fill * 100));
	const std::string dropped = isModule ? DescribeGaps(queue) : std::format("{} skipped", queue.gaps);
	TextLeftOf(right, textTop, hasLost ? colors.warn : color, dropped);
	EndPlacedItems(origin, ImVec2(width, height));
}

} // namespace ui
