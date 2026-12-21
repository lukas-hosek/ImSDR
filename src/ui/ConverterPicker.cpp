// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ConverterPicker.hpp"

#include "modules/panels/RecordingText.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>
#include <span>
#include <string>
#include <vector>

namespace ui
{

using Mixing = dsp::Converter::Mixing;

// At 1x scale
constexpr float kPopoverWidth = 410.0f;
constexpr bevel::EditableListColumns kPresetColumns = {.value = 112.0f, .note = 76.0f};
constexpr float kControlColumn = 14.0f + 84.0f; // the popover's padding, then the labels
constexpr float kRuleMargin = 1.0f;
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

static bevel::EditableRow PresetRow(const std::string& name, const char* tag, const dsp::Converter& converter)
{
	const MixingText* const mixing = FindMixingText(converter.mixing);
	return {
		.name = name,
		.tag = tag,
		.value = mixing != nullptr ? FormatLo(converter.loFrequency) + " M" : "—",
		.note = mixing != nullptr ? mixing->formula : "",
	};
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

ConverterPicker::ConverterPicker(engine::Receiver& receiver)
	: _receiver(receiver), _key("converter", {{"converter", DrawConverterIcon}}),
	  _popover("converter popover", kPopoverWidth), _loDial("lo"), _mixingKeys("mixing", MixingKeys()),
	  _presets("presets", kPresetColumns), _saveButton("Save as preset…")
{
	_loDial.SetSize(kLoDialHeight, kLoDigitSize);
}

void ConverterPicker::Render(const ImRect& popoverArea)
{
	RenderKey();
	const ImVec2 anchor = _key.KeyRect(0).GetCenter();
	if (!_popover.Begin(popoverArea, bevel::PopoverEdge::Top, anchor, bevel::PopoverHint::Right))
	{
		if (const std::optional<bevel::EditableListAction> action = _presets.FinishRenaming())
			Handle(*action);
		return;
	}
	const std::string lockHolder = _receiver.LockHolder();
	bevel::Form::Section("CONVERTER");
	{
		const bevel::GreyedOut greyedOut(!lockHolder.empty());
		RenderPresets();
	}
	bevel::Form::Rule(kRuleMargin);
	bevel::Form::Section("MANUAL");
	RenderManual(!lockHolder.empty());
	if (!lockHolder.empty())
		bevel::Form::LockNote(modules::LockText(lockHolder).c_str());
	if (bevel::Form::ButtonRow("", _saveButton, !lockHolder.empty() || FindPreset()))
		SavePreset();
	_popover.End();
}

void ConverterPicker::RenderKey()
{
	const bool isFile = _receiver.Source().AsFileSource() != nullptr;
	const bool isOn = _receiver.Converter().mixing != Mixing::None;
	_key.SetDot(0, isOn ? bevel::GetStyle().colors.accentText : 0);
	if (_key.Render(_popover.IsOpen() ? 1u : 0u, isFile ? 1u : 0u) == 0)
		_popover.Open();
	// The key is the last item, and greyed out it can still explain itself
	if (ImGui::IsItemHovered())
		bevel::Tooltip(isFile ? "Not used with a file: it already stores the RF" : "Converter");
}

void ConverterPicker::RenderPresets()
{
	const std::optional<size_t> inUse = FindPreset();
	std::vector<bevel::EditableRow> rows;
	for (const engine::ConverterPreset& preset : _receiver.ConverterPresets().All())
	{
		const bool isOwn = _receiver.ConverterPresets().IsOwn(rows.size());
		rows.push_back(PresetRow(preset.name, isOwn ? "yours" : "", preset.converter));
		rows.back().editable = isOwn;
	}
	if (!inUse)
	{
		rows.push_back(PresetRow("Manual", "unsaved", _receiver.Converter()));
		rows.back().editable = false;
	}
	_presets.Mark(inUse.value_or(rows.size() - 1));
	if (const std::optional<bevel::EditableListAction> action = _presets.Render(rows))
		Handle(*action);
}

void ConverterPicker::SavePreset()
{
	const dsp::Converter& converter = _receiver.Converter();
	const std::string name = std::format("LO {} MHz", converter.loFrequency / 1e6);
	_presets.StartRenaming(_receiver.ConverterPresets().Add({name, converter}));
}

std::optional<size_t> ConverterPicker::FindPreset() const
{
	const std::span<const engine::ConverterPreset> all = _receiver.ConverterPresets().All();
	const auto found = std::ranges::find(all, _receiver.Converter(), &engine::ConverterPreset::converter);
	if (found == all.end())
		return std::nullopt;
	return static_cast<size_t>(found - all.begin());
}

void ConverterPicker::Handle(const bevel::EditableListAction& action)
{
	using Kind = bevel::EditableListAction::Kind;
	engine::ConverterPresets& presets = _receiver.ConverterPresets();
	switch (action.kind)
	{
	case Kind::Click:
		// The row behind them is the converter in use
		if (action.row < presets.All().size())
			_receiver.SetConverter(presets.All()[action.row].converter);
		break;
	case Kind::Rename: presets.Rename(action.row, action.name); break;
	case Kind::Remove: presets.Remove(action.row); break;
	}
}

void ConverterPicker::RenderManual(bool isLocked)
{
	dsp::Converter converter = _receiver.Converter();
	bool hasChanged = false;

	bevel::Form::Row("LO", kControlColumn, kLoDialHeight);
	int64_t lo = std::llround(converter.loFrequency);
	if (_loDial.Render(lo, 0, kHighestLo, isLocked ? bevel::DialState::Disabled : bevel::DialState::Normal))
	{
		converter.loFrequency = static_cast<double>(lo);
		hasChanged = true;
		if (converter.mixing == Mixing::None)
			converter.mixing = Mixing::SdrPlusLo;
	}

	const MixingText* const current = FindMixingText(converter.mixing);
	const uint32_t onMask = current != nullptr ? 1u << (current - kMixingTexts.data()) : 0u;
	const int picked = bevel::Form::KeyRow("RF =", _mixingKeys, onMask, kControlColumn, isLocked ? ~0u : 0u);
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

	bevel::Form::TextRow("Tuner", FormatTuner(_receiver.TunerFrequency()).c_str(), kControlColumn);

	if (hasChanged)
		_receiver.SetConverter(converter);
}

} // namespace ui
