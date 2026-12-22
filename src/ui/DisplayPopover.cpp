// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/DisplayPopover.hpp"

#include "ui/WaterfallPalette.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <span>
#include <string>

namespace ui
{

// At 1x scale, from the plate PopDisplay
constexpr float kDisplayPopoverWidth = 340.0f;
constexpr float kDisplayControlColumn = 14.0f + 110.0f; // the popover's padding, then the labels
constexpr float kDisplayRuleMargin = 4.0f;

struct WindowChoice
{
	dsp::WindowFunction function;
	const char* name;
	const char* note;
};

constexpr std::array<WindowChoice, 3> kWindowChoices = {{
	{dsp::WindowFunction::Hann, "Hann", "narrowest peaks"},
	{dsp::WindowFunction::BlackmanHarris, "Blackman-Harris", "skirts below −92 dB"},
	{dsp::WindowFunction::FlatTop, "Flat top", "exact levels"},
}};

// The values of the keys, in their order
constexpr std::array<int, 4> kAveragedLines = {1, 2, 4, 8};
constexpr std::array<int, 4> kLineRates = {10, 25, 50, 100};
constexpr std::array<int, 4> kLinesPerRow = {1, 2, 4, 8};
// From the fewest frames to vsync
constexpr std::array<int, 4> kRefreshesPerFrame = {4, 3, 2, 1};

// A baseline, and a spectrum's trace above it
static void DrawDisplayIcon(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::icons::IconScale(key);
	const ImVec2 centre = key.GetCenter();
	const float thickness = 2.0f * scale;
	draw->AddLine(centre + ImVec2(-6.0f, 5.5f) * scale, centre + ImVec2(6.0f, 5.5f) * scale, color, thickness);
	std::array<ImVec2, 6> trace = {{{-6.0f, 2.0f}, {-3.0f, -1.0f}, {-1.0f, 1.0f}, {1.5f, -5.0f}, {4.0f, 0.0f},
		{6.0f, -2.0f}}};
	for (ImVec2& point : trace)
		point = centre + point * scale;
	draw->AddPolyline(trace.data(), static_cast<int>(trace.size()), color, ImDrawFlags_None, thickness);
}

// "488 Hz/bin", "30.5 Hz/bin", "7.81 kHz/bin"
static std::string FormatBinWidth(double hz)
{
	// Rounded to three digits, 999.6 Hz would read 1e+03
	if (hz >= 999.5)
		return std::format("{:.3g} kHz/bin", hz / 1000);
	return std::format("{:.3g} Hz/bin", hz);
}

// "One row per 4 lines, keeping the strongest, so short bursts survive · ≈ 1 min on screen"
static std::string DescribeWaterfallSpeed(int linesPerRow, int lineRate, float rows)
{
	std::string text = linesPerRow == 1
		? "One row per line"
		: std::format("One row per {} lines, keeping the strongest, so short bursts survive", linesPerRow);
	if (rows < 1)
		return text;
	const double seconds = static_cast<double>(rows) * linesPerRow / lineRate;
	const std::string shown =
		seconds >= 120 ? std::format("{} min", std::lround(seconds / 60)) : std::format("{} s", std::lround(seconds));
	return std::format("{} · ≈ {} on screen", text, shown);
}

static std::vector<bevel::KeySpec> FrameCapKeys(float refreshRate)
{
	std::vector<bevel::KeySpec> keys;
	for (const int refreshes : kRefreshesPerFrame)
		keys.push_back({refreshes == 1 ? "Vsync" : std::to_string(std::lround(refreshRate / refreshes))});
	return keys;
}

// A row of keys, each for one of the values. Returns true when the user picked one.
static bool RenderChoiceRow(const char* label, bevel::KeyGroup& keys, std::span<const int> values, int& value)
{
	const auto current = std::ranges::find(values, value);
	const uint32_t onMask = current != values.end() ? 1u << (current - values.begin()) : 0u;
	const int picked = bevel::Form::KeyRow(label, keys, onMask, kDisplayControlColumn);
	if (picked < 0)
		return false;
	value = values[static_cast<size_t>(picked)];
	return true;
}

static void ValidateChoice(int& value, std::span<const int> choices, int defaultValue)
{
	if (!std::ranges::contains(choices, value))
		value = defaultValue;
}

void DisplaySettings::Validate()
{
	const DisplaySettings defaults;
	int& size = spectrum.transform.size;
	if (size < gpu::SpectrumAnalyzer::kMinSize || size > gpu::SpectrumAnalyzer::kMaxSize ||
		!std::has_single_bit(static_cast<uint32_t>(size)))
		size = defaults.spectrum.transform.size;
	ValidateChoice(spectrum.transform.lineRate, kLineRates, defaults.spectrum.transform.lineRate);
	ValidateChoice(spectrum.averagedLines, kAveragedLines, defaults.spectrum.averagedLines);
	ValidateChoice(spectrum.linesPerRow, kLinesPerRow, defaults.spectrum.linesPerRow);
	ValidateChoice(refreshesPerFrame, kRefreshesPerFrame, defaults.refreshesPerFrame);
	if (palette < 0 || palette >= static_cast<int>(WaterfallPalettes().size()))
		palette = defaults.palette;
}

DisplayPopover::DisplayPopover()
	: _key("display", {{"display", DrawDisplayIcon}}), _popover("display popover", kDisplayPopoverWidth),
	  _averagingKeys("averaging", {{"Off"}, {"2"}, {"4"}, {"8"}}),
	  _lineRateKeys("linerate", {{"10"}, {"25"}, {"50"}, {"100"}}),
	  _speedKeys("speed", {{"1×"}, {"1/2"}, {"1/4"}, {"1/8"}}), _frameCapKeys("framecap", {})
{
	for (const WindowChoice& choice : kWindowChoices)
		_windowOptions.push_back({.label = choice.name, .note = choice.note});
	for (const WaterfallPalette& palette : WaterfallPalettes())
		_paletteOptions.push_back({.label = palette.name, .swatch = {palette.stops.begin(), palette.stops.end()}});
}

void DisplayPopover::Render(const ImRect& popoverArea, DisplaySettings& settings, const DisplayFacts& facts)
{
	if (_key.Render(_popover.IsOpen() ? 1u : 0u) == 0)
		_popover.Open();
	if (_key.HoveredKey() == 0)
		bevel::Tooltip("Display settings");
	const ImVec2 anchor = _key.KeyRect(0).GetCenter();
	if (!_popover.Begin(popoverArea, bevel::PopoverEdge::Top, anchor, bevel::PopoverHint::Left))
		return;
	RenderSpectrum(settings.spectrum, facts.sampleRate);
	bevel::Form::Rule(kDisplayRuleMargin);
	RenderWaterfall(settings, facts);
	bevel::Form::Rule(kDisplayRuleMargin);
	RenderFrameCap(settings.refreshesPerFrame, facts.refreshRate);
	_popover.End();
}

void DisplayPopover::RenderSpectrum(LiveSpectrumSettings& settings, double sampleRate)
{
	bevel::Form::Section("FFT");
	int& size = settings.transform.size;
	// What a bin is wide depends on the source, so the list is made afresh
	_sizeOptions.clear();
	int selected = -1;
	for (int option = gpu::SpectrumAnalyzer::kMinSize; option <= gpu::SpectrumAnalyzer::kMaxSize; option *= 2)
	{
		if (option == size)
			selected = static_cast<int>(_sizeOptions.size());
		const std::string note = sampleRate > 0 ? FormatBinWidth(sampleRate / option) : "";
		_sizeOptions.push_back({.label = std::to_string(option), .note = note});
	}
	const std::string preview =
		sampleRate > 0 ? std::format("{} · {}", size, FormatBinWidth(sampleRate / size)) : std::to_string(size);
	bevel::Form::Row("Bins", kDisplayControlColumn);
	const int pickedSize = _sizeList.Render(preview, selected, _sizeOptions);
	if (pickedSize >= 0)
		size = gpu::SpectrumAnalyzer::kMinSize << pickedSize;

	const auto window = std::ranges::find(kWindowChoices, settings.transform.window, &WindowChoice::function);
	bevel::Form::Row("Window", kDisplayControlColumn);
	const int windowIndex = static_cast<int>(window - kWindowChoices.begin());
	const int pickedWindow = _windowList.Render(window->name, windowIndex, _windowOptions);
	if (pickedWindow >= 0)
		settings.transform.window = kWindowChoices[static_cast<size_t>(pickedWindow)].function;

	RenderChoiceRow("Averaging", _averagingKeys, kAveragedLines, settings.averagedLines);
	RenderChoiceRow("Line rate", _lineRateKeys, kLineRates, settings.transform.lineRate);
	bevel::Form::Unit("/s");
	bevel::Form::Caption("Spectrum lines per second, on the DSP clock");
}

void DisplayPopover::RenderWaterfall(DisplaySettings& settings, const DisplayFacts& facts)
{
	bevel::Form::Section("WATERFALL");
	const std::span<const WaterfallPalette> palettes = WaterfallPalettes();
	const int palette = std::clamp(settings.palette, 0, static_cast<int>(palettes.size()) - 1);
	bevel::Form::Row("Palette", kDisplayControlColumn);
	const int picked = _paletteList.Render(palettes[static_cast<size_t>(palette)].name, palette, _paletteOptions);
	if (picked >= 0)
		settings.palette = picked;

	int& linesPerRow = settings.spectrum.linesPerRow;
	RenderChoiceRow("Speed", _speedKeys, kLinesPerRow, linesPerRow);
	bevel::Form::Caption(
		DescribeWaterfallSpeed(linesPerRow, settings.spectrum.transform.lineRate, facts.waterfallRows).c_str());
}

void DisplayPopover::RenderFrameCap(int& refreshesPerFrame, float refreshRate)
{
	bevel::Form::Section("SCREEN");
	if (refreshRate != _frameCapRefreshRate)
	{
		_frameCapKeys.SetKeys(FrameCapKeys(refreshRate));
		_frameCapRefreshRate = refreshRate;
	}
	RenderChoiceRow("Frame cap", _frameCapKeys, kRefreshesPerFrame, refreshesPerFrame);
	bevel::Form::Unit("fps");
	bevel::Form::Caption(std::format("Fractions of the display's {} Hz", std::lround(refreshRate)).c_str());
}

} // namespace ui
