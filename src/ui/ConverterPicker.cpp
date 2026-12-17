// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ConverterPicker.hpp"

#include "engine/ConverterPreset.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

using Mixing = dsp::Converter::Mixing;

// At 1x scale
constexpr float kPopoverWidth = 410.0f;
constexpr float kRowHeight = 22.0f;
constexpr float kMixingColumn = 76.0f;
constexpr float kMixingIndent = 10.0f;
constexpr float kColumnGap = 8.0f;
constexpr float kNoteGap = 6.0f;
constexpr float kNoteSize = 10.0f;
constexpr float kControlColumn = 84.0f;
constexpr float kLoDialHeight = 28.0f;
constexpr float kLoDigitSize = 16.0f;

constexpr int64_t kHighestLo = 99'999'999'999;

struct MixingText
{
	Mixing mixing;
	const char* formula;
	const char* explanation;
};

// In the order of their keys
constexpr std::array<MixingText, 3> kMixingTexts = {{
	{Mixing::SdrPlusLo, "SDR + LO", "Down-converter with the LO below RF, e.g. a satellite LNB."},
	{Mixing::SdrMinusLo, "SDR − LO", "Up-converter: the LO is added before the SDR, e.g. HF into VHF."},
	{Mixing::LoMinusSdr, "LO − SDR", "LO above RF: the spectrum arrives mirrored. The app flips it back."},
}};
constexpr const char* kNoConverterExplanation = "Off: dials show the tuner frequency.";

// Null without a converter
static const MixingText* FindMixingText(Mixing mixing)
{
	const auto text = std::ranges::find(kMixingTexts, mixing, &MixingText::mixing);
	return text != kMixingTexts.end() ? &*text : nullptr;
}

static std::vector<bevel::KeySpec> MixingKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const MixingText& text : kMixingTexts)
		keys.push_back({text.formula});
	return keys;
}

// "9 750.000"
static std::string FormatLo(double hz)
{
	const std::string megahertz = std::format("{:.3f}", hz / 1e6);
	const size_t point = megahertz.size() - 4;
	if (point <= 3)
		return megahertz;
	return megahertz.substr(0, point - 3) + ' ' + megahertz.substr(point - 3);
}

// "739.550 000 MHz"
static std::string FormatTuner(double hz)
{
	const int64_t wholeHz = std::llround(hz);
	const int64_t kilohertz = wholeHz / 1000;
	return std::format("{}.{:03} {:03} MHz", kilohertz / 1000, kilohertz % 1000, wholeHz % 1000);
}

static void DrawConverterIcon(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::DpiScale();
	const ImVec2 centre = key.GetCenter();
	const float thickness = 1.5f * scale;
	const ImVec2 arm(4.1f * scale, 4.1f * scale);
	draw->AddCircle(centre, 5.8f * scale, color, 0, thickness);
	draw->AddLine(centre - arm, centre + arm, color, thickness);
	draw->AddLine(centre + ImVec2(arm.x, -arm.y), centre + ImVec2(-arm.x, arm.y), color, thickness);
}

// In the middle of a row
static void DrawCell(const ImRect& row, float left, ImU32 color, std::string_view text)
{
	const float top = std::floor(row.GetCenter().y - ImGui::GetFontSize() / 2);
	ImGui::GetWindowDrawList()->AddText(
		ImVec2(std::floor(left), top), color, text.data(), text.data() + text.size());
}

static float TextWidth(std::string_view text)
{
	return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x;
}

ConverterPicker::ConverterPicker(engine::Receiver& receiver)
	: _receiver(receiver), _key("converter", {{"converter", DrawConverterIcon}}),
	  _popover("converter popover", kPopoverWidth), _loDial("lo"), _mixingKeys("mixing", MixingKeys())
{
	_loDial.SetSize(kLoDialHeight, kLoDigitSize);
}

void ConverterPicker::Render(const ImRect& popoverArea)
{
	RenderKey();
	const ImVec2 anchor = _key.KeyRect(0).GetCenter();
	if (!_popover.Begin(popoverArea, bevel::PopoverEdge::Top, anchor, bevel::PopoverHint::Right))
		return;
	bevel::Popover::Section("CONVERTER");
	RenderPresets();
	bevel::Popover::Rule();
	bevel::Popover::Section("MANUAL");
	RenderManual();
	_popover.End();
}

void ConverterPicker::RenderKey()
{
	const bool isFile = _receiver.Source().AsFileSource() != nullptr;
	const bool isOn = _receiver.Converter().mixing != Mixing::None;
	if (_key.Render(isOn ? 1u : 0u, isFile ? 1u : 0u) == 0)
		_popover.Open();
	// The key is the last item, and greyed out it can still explain itself
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", isFile ? "Not used with a file: it already stores the RF" : "Converter");
}

void ConverterPicker::RenderPresets()
{
	// A copy, because a click changes it
	const dsp::Converter converter = _receiver.Converter();
	bool isPreset = false;
	for (const engine::ConverterPreset& preset : engine::BuiltInConverters())
	{
		const bool isSelected = preset.converter == converter;
		isPreset |= isSelected;
		RenderPreset(preset.name, "", preset.converter, isSelected);
	}
	if (!isPreset)
		RenderPreset("Manual", "unsaved", converter, true);
	// The rows have no space between them, but the list has one below it
	ImGui::Dummy(ImVec2(0, 0));
}

void ConverterPicker::RenderPreset(
	std::string_view name, std::string_view note, const dsp::Converter& converter, bool isSelected)
{
	const float scale = bevel::DpiScale();
	const bevel::Fonts& fonts = bevel::GetStyle().fonts;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const bevel::PopoverRow row =
		bevel::Popover::ListRow(std::string(name).c_str(), std::round(kRowHeight * scale), isSelected);
	const MixingText* const mixing = FindMixingText(converter.mixing);
	const std::string lo = mixing != nullptr ? FormatLo(converter.loFrequency) + " M" : "—";

	const float mixingLeft = row.rect.Max.x - kMixingColumn * scale;
	ImGui::PushFont(nullptr, fonts.smallSize);
	DrawCell(row.rect, row.rect.Min.x, colors.text, name);
	const float noteLeft = row.rect.Min.x + TextWidth(name) + kNoteGap * scale;
	DrawCell(row.rect, mixingLeft - kColumnGap * scale - TextWidth(lo), colors.valueText, lo);
	ImGui::PopFont();

	ImGui::PushFont(fonts.italic, kNoteSize);
	DrawCell(row.rect, noteLeft, colors.mutedText, note);
	ImGui::PopFont();

	ImGui::PushFont(nullptr, fonts.captionSize);
	if (mixing != nullptr)
		DrawCell(row.rect, mixingLeft + kMixingIndent * scale, colors.mutedText, mixing->formula);
	ImGui::PopFont();

	if (row.isClicked)
		_receiver.SetConverter(converter);
}

void ConverterPicker::RenderManual()
{
	dsp::Converter converter = _receiver.Converter();
	bool hasChanged = false;

	bevel::Popover::Row("LO", kControlColumn, kLoDialHeight);
	int64_t lo = std::llround(converter.loFrequency);
	if (_loDial.Render(lo, 0, kHighestLo))
	{
		converter.loFrequency = static_cast<double>(lo);
		hasChanged = true;
		if (converter.mixing == Mixing::None)
			converter.mixing = Mixing::SdrPlusLo;
	}

	bevel::Popover::Row("RF =", kControlColumn);
	const MixingText* const current = FindMixingText(converter.mixing);
	ImGui::PushFont(nullptr, bevel::GetStyle().fonts.smallSize);
	_mixingKeys.SetHeight(bevel::Bevel::FieldHeight());
	const int picked = _mixingKeys.Render(current != nullptr ? 1u << (current - kMixingTexts.data()) : 0u);
	ImGui::PopFont();
	if (picked >= 0)
	{
		converter.mixing = kMixingTexts[static_cast<size_t>(picked)].mixing;
		hasChanged = true;
	}

	ImGui::PushStyleColor(ImGuiCol_Text, bevel::GetStyle().colors.mutedText);
	ImGui::PushFont(bevel::GetStyle().fonts.italic, bevel::GetStyle().fonts.captionSize);
	ImGui::TextUnformatted(current != nullptr ? current->explanation : kNoConverterExplanation);
	ImGui::PopFont();
	ImGui::PopStyleColor();

	bevel::Popover::Row("Tuner", kControlColumn);
	ImGui::PushStyleColor(ImGuiCol_Text, bevel::GetStyle().colors.valueText);
	ImGui::TextUnformatted(FormatTuner(_receiver.TunerFrequency()).c_str());
	ImGui::PopStyleColor();

	if (hasChanged)
		_receiver.SetConverter(converter);
}

} // namespace ui
