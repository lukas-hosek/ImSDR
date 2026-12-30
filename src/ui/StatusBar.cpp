// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/StatusBar.hpp"

#include "platform/Process.hpp"

#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>
#include <imgui_bevel/ThemeRegistry.hpp>
#include <vector>

namespace ui
{

// At 1x scale
constexpr float kHeight = 25.0f; // with the rule above it
constexpr float kPadding = 10.0f;
constexpr float kReadoutGap = 22.0f;
constexpr float kThemeKeyHeight = 18.0f;
constexpr auto kCpuLoadPeriod = std::chrono::seconds(1);

// For something of the given height, in the space under the rule
static float CentredTop(const ImRect& bar, float height)
{
	const float top = bar.Min.y + bevel::Bevel::RuleHeight();
	return std::floor((top + bar.Max.y - height) / 2);
}

// Draws text at the position and moves it to the right end
static void AppendText(ImVec2& position, ImU32 color, const std::string& text)
{
	ImGui::GetWindowDrawList()->AddText(position, color, text.c_str());
	// For the tests, which read the logged text: a draw list doesn't log its own
	if (ImGui::GetCurrentContext()->LogEnabled)
		ImGui::LogRenderedText(&position, text.c_str());
	position.x += ImGui::CalcTextSize(text.c_str()).x;
}

// Returns where it is, from the left end of the label to the right end of the value, as high as the bar
static ImRect AppendReadout(
	ImVec2& position, const ImRect& bar, const std::string& label, const std::string& value, bool isWarning = false)
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	position.x += std::round(kReadoutGap * bevel::DpiScale());
	const float left = position.x;
	AppendText(position, isWarning ? colors.warn : colors.mutedText, label + " ");
	AppendText(position, isWarning ? colors.warn : colors.valueText, value);
	return ImRect(left, bar.Min.y, position.x, bar.Max.y);
}

StatusBar::StatusBar() : _measuredAt(std::chrono::steady_clock::now()), _measuredCpuTime(platform::UsedCpuTime())
{
	bevel::ApplyTheme(bevel::Themes()[_themeIndex]);
}

const std::string& StatusBar::ThemeName() const { return bevel::Themes()[_themeIndex].name; }

void StatusBar::SetTheme(std::string_view name)
{
	const bevel::Theme* const theme = bevel::FindTheme(name);
	if (theme == nullptr)
		return;
	_themeIndex = static_cast<size_t>(theme - bevel::Themes().data());
	bevel::ApplyTheme(*theme);
}

float StatusBar::Height() { return std::round(kHeight * bevel::DpiScale()); }

void StatusBar::Render(ImVec2 position, float width, const engine::Receiver& receiver, const dsp::QueueHealth& spectrum,
	const std::string& error, const ImRect& tooltipArea)
{
	const ImRect bar(position, position + ImVec2(width, Height()));
	bevel::Bevel::DrawEtchedRule(ImGui::GetWindowDrawList(), bar.Min.x, bar.Max.x, bar.Min.y);
	ImGui::PushFont(nullptr, bevel::GetStyle().fonts.captionSize);

	const modules::IIqSource& source = receiver.Source();
	const modules::SourceStatus status = source.GetStatus();
	std::string description = error;
	if (description.empty())
		description = status.error.IsEmpty() ? status.device.View() : status.error.View();
	const double sampleRate = source.SampleRate();
	MeasureCpuLoad();

	ImVec2 cursor(bar.Min.x + std::round(kPadding * bevel::DpiScale()), CentredTop(bar, ImGui::GetFontSize()));
	AppendText(cursor, bevel::GetStyle().colors.mutedText, description);
	AppendReadout(cursor, bar, "Rate", sampleRate > 0 ? std::format("{:.3f} MS/s", sampleRate / 1e6) : "–");
	// Both keep the warning colour for the rest of the run, as the tooltip tells where it happened
	const uint32_t droppedCount = receiver.DroppedCount();
	const bool hasLost = droppedCount > 0;
	// Always as wide as two digits, so that the readouts after it stay in place
	const ImRect buffer =
		AppendReadout(cursor, bar, "Buffer", std::format("{:2.0f} %", receiver.BufferFill() * 100), hasLost);
	const ImRect dropped = AppendReadout(cursor, bar, "Dropped", std::format("{}", droppedCount), hasLost);
	AppendReadout(cursor, bar, "CPU", std::format("{} %", _cpuPercent));
	ImGui::PopFont();

	for (const ImRect& readout : {buffer, dropped})
	{
		if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(readout.Min, readout.Max))
			RenderHealthTooltip(receiver, spectrum, tooltipArea, ImVec2(readout.GetCenter().x, bar.Min.y));
	}
	RenderThemeKey(bar);
}

void StatusBar::MeasureCpuLoad()
{
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	const std::chrono::duration<double> elapsed = now - _measuredAt;
	if (elapsed < kCpuLoadPeriod)
		return;
	const std::chrono::nanoseconds cpuTime = platform::UsedCpuTime();
	_cpuPercent = static_cast<int>(std::lround(100 * ((cpuTime - _measuredCpuTime) / elapsed)));
	_measuredAt = now;
	_measuredCpuTime = cpuTime;
}

void StatusBar::RenderHealthTooltip(const engine::Receiver& receiver, const dsp::QueueHealth& spectrum,
	const ImRect& tooltipArea, ImVec2 anchor)
{
	std::vector<ModuleHealth> rows{{receiver.Source().Label(), receiver.SourceHealth()}};
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : receiver.Demodulators())
		rows.push_back({demodulator->Label(), demodulator->Health()});
	rows.push_back({receiver.Recorder().Label(), receiver.Recorder().Health()});
	_healthTooltip.Render(tooltipArea, anchor, rows, spectrum);
}

void StatusBar::RenderThemeKey(const ImRect& bar)
{
	const float height = std::round(kThemeKeyHeight * bevel::DpiScale());
	_themePicker.SetHeight(height);
	const float left = bar.Max.x - std::round(kPadding * bevel::DpiScale()) - _themePicker.Width();
	ImGui::SetCursorScreenPos(ImVec2(left, CentredTop(bar, height)));
	const int picked = _themePicker.Render(_themeIndex);
	if (_themePicker.IsHovered())
		bevel::Tooltip("Theme");
	if (picked < 0)
		return;
	_themeIndex = static_cast<size_t>(picked);
	bevel::ApplyTheme(bevel::Themes()[_themeIndex]);
}

} // namespace ui
