// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioPanel.hpp"

#include "dsp/ToneSquelch.hpp"
#include "modules/panels/LevelScale.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

constexpr int kVolumeSteps = 100;
constexpr float kAudioMeterRange = 50.0f; // dB
constexpr int kSquelchStops = static_cast<int>(kHighestSquelch - kLowestSquelch) + 2; // and off

constexpr const char* kWfmDeEmphasisHelp = "Broadcast FM standard: 50 µs in Europe and most of the world, 75 µs in the "
	"Americas and South Korea.";
constexpr const char* kNfmDeEmphasisHelp = "Two-way radio (amateur, PMR, marine) pre-emphasises voice at 6 dB per "
	"octave across 300–3000 Hz: a 750 µs network. Turn it off when feeding a data decoder.";

constexpr const char* kAmAgcHelp = "Follows the carrier, not the audio, so the modulation doesn't pump it. Slow "
	"suits broadcasting; Fast follows fading.";
constexpr const char* kSsbAgcHelp = "Falls at once on a strong signal. Hang holds the gain through the pauses in "
	"speech, so the noise doesn't rise between words; then it recovers with the decay.";
constexpr const char* kCwAgcHelp = "Hang holds the gain between characters, so the noise doesn't rise in the gaps. "
	"Fast suits weak signals and changing stations.";

constexpr const char* kRadioNameFields = "{date}, {time}, {mode}, {freq}, {label} and {rate}";

// "12.5k", "250"
static std::string FormatFilterWidth(double width)
{
	return width >= 1'000 ? std::format("{:g}k", width / 1e3) : std::format("{:g}", width);
}

// The keys of the Filter row are those of the mode
static std::array<bevel::KeyGroup, kRadioModes.size()> MakeFilterKeys()
{
	const auto make = [](RadioMode mode)
	{
		std::vector<bevel::KeySpec> keys;
		for (const double width : FilterWidths(mode))
			keys.push_back({FormatFilterWidth(width)});
		return bevel::KeyGroup(std::format("filter {}", ModeName(mode)), std::move(keys));
	};
	return {make(RadioMode::Wfm), make(RadioMode::Nfm), make(RadioMode::Am), make(RadioMode::Usb),
		make(RadioMode::Lsb), make(RadioMode::Cw)};
}

static std::vector<bevel::KeySpec> MakeKeys(std::initializer_list<const char*> labels)
{
	std::vector<bevel::KeySpec> keys;
	for (const char* label : labels)
		keys.push_back({label});
	return keys;
}

static std::vector<bevel::KeySpec> MakeModeKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const RadioMode mode : kRadioModes)
		keys.push_back({ModeName(mode)});
	return keys;
}

static std::vector<bevel::KeySpec> MakeNumberKeys(std::span<const double> values, const char* unit)
{
	std::vector<bevel::KeySpec> keys;
	for (const double value : values)
		keys.push_back({value > 0 ? std::format("{:g}{}", value, unit) : "Off"});
	return keys;
}

// "off", "50 ms", "1.5 s"
static std::string FormatAgcHang(double seconds)
{
	if (seconds == 0)
		return "off";
	return seconds < 1 ? std::format("{:g} ms", seconds * 1e3) : std::format("{:g} s", seconds);
}

// "Hang 500 ms, decay 1 s"; AM has no hang
static std::string DescribeAgcPreset(const AgcPreset& preset)
{
	if (preset.hang == 0)
		return std::format("Decay {:g} s", preset.decay);
	return std::format("Hang {}, decay {:g} s", FormatAgcHang(preset.hang), preset.decay);
}

// A row with a slider whose stops are a list of values. The value is one of them, as the settings are limited to them.
static void AgcStopSliderRow(
	const char* label, bevel::StopSlider& slider, std::span<const double> stops, double& value, const std::string& text,
	const char* hint)
{
	bevel::Form::Row(label, kSettingsControlColumn);
	const auto current = std::ranges::find(stops, value);
	int stop = current == stops.end() ? 0 : static_cast<int>(current - stops.begin());
	if (slider.Render(stop, static_cast<int>(stops.size()), text))
		value = stops[static_cast<size_t>(stop)];
	if (ImGui::IsItemHovered())
		bevel::Tooltip(hint);
}

// A row with a slider in whole dB
static void AgcGainSliderRow(
	const char* label, bevel::StopSlider& slider, float lowest, float highest, float& gain, const char* hint)
{
	bevel::Form::Row(label, kSettingsControlColumn);
	int stop = static_cast<int>(std::lround(gain - lowest));
	if (slider.Render(stop, static_cast<int>(highest - lowest) + 1, std::format("{:.0f} dB", gain)))
		gain = lowest + static_cast<float>(stop);
	if (ImGui::IsItemHovered())
		bevel::Tooltip(hint);
}

// A row with one key for each of the values that a setting can have
template <class Values, class Value>
static void ChoiceRow(const char* label, bevel::KeyGroup& keys, const Values& values, Value& value,
	float controlColumn, uint32_t disabledMask = 0)
{
	const auto current = std::ranges::find(values, value);
	const int picked = bevel::Form::KeyRow(label, keys, 1u << (current - values.begin()), controlColumn, disabledMask);
	if (picked >= 0)
		value = values[static_cast<size_t>(picked)];
}

RadioPanel::RadioPanel(RadioModule& radio, IPanelHost& host)
	: _radio(radio), _host(host), _modeKeys("mode", MakeModeKeys()), _filterKeys(MakeFilterKeys()),
	  _wfmDeEmphasisKeys("wfm de-emphasis", MakeNumberKeys(kWfmDeEmphases, " µs")),
	  _nfmDeEmphasisKeys("nfm de-emphasis", MakeKeys({"750 µs", "Off"})),
	  _amDetectorKeys("am detector", MakeKeys({"Envelope", "Sync"})),
	  _noiseReductionKeys("noise reduction", MakeKeys({"Off", "Low", "High"})),
	  _cwPitchKeys("cw pitch", MakeNumberKeys(kCwPitches, "")), _agcKeys("agc", MakeKeys({"Off", "Slow", "Fast"}))
{
	_toneOptions.push_back("Off");
	for (const double tone : dsp::kCtcssTones)
		_toneOptions.push_back(std::format("{:.1f} Hz", tone));
	for (const double step : kSnapSteps)
		_snapOptions.push_back(step < 1'000 ? std::format("{:g} Hz", step) : std::format("{:g} kHz grid", step / 1e3));
}

std::string RadioPanel::Title() const { return std::format("RADIO {}", _radio.Number()); }

std::string RadioPanel::Summary() const
{
	const std::string summary =
		std::format("{:.3f} {}", _radio.GetBand().center / 1e6, ModeName(_radio.Settings().mode));
	return _radio.IsSpanTooNarrow() ? summary + " · span too narrow" : summary;
}

void RadioPanel::DrawBody()
{
	RadioSettings settings = _radio.Settings();
	ChoiceRow("", _modeKeys, kRadioModes, settings.mode, kPanelControlColumn);
	DrawFilter(settings);
	DrawSquelch(settings);
	DrawVolume(settings);
	DrawAudioLevel();
	DrawRds();
	if (_radio.IsSpanTooNarrow())
		bevel::Form::Caption("Silent: the filter is wider than the span");
	if (settings != _radio.Settings())
		_radio.SetSettings(settings);
}

void RadioPanel::DrawFilter(RadioSettings& settings)
{
	const std::span<const double> widths = FilterWidths(settings.mode);
	const ModeSettings& mode = CurrentModeSettings(settings);
	// After dragging an edge, no key may fit
	const auto current = std::ranges::find_if(widths, [&](double width)
	{
		const FilterEdges preset = FilterPreset(settings.mode, width);
		return preset.low == mode.lowEdge && preset.high == mode.highEdge;
	});
	bevel::KeyGroup& keys = _filterKeys[static_cast<size_t>(settings.mode)];
	const int picked = bevel::Form::KeyRow("Filter", keys, 1u << (current - widths.begin()), kPanelControlColumn);
	if (picked >= 0)
		SetFilterWidth(settings, widths[static_cast<size_t>(picked)]);
}

void RadioPanel::DrawSquelch(RadioSettings& settings)
{
	std::optional<float>& squelch = CurrentModeSettings(settings).squelch;
	bevel::Form::Row("Squelch", kPanelControlColumn);
	// The first stop is off
	int stop = squelch ? static_cast<int>(*squelch - kLowestSquelch) + 1 : 0;
	const std::string text = squelch ? std::format("{:.0f} dB", *squelch) : "off";
	if (_squelchSlider.Render(stop, kSquelchStops, text))
		squelch = stop > 0 ? std::optional(kLowestSquelch + static_cast<float>(stop - 1)) : std::nullopt;
}

void RadioPanel::DrawVolume(RadioSettings& settings)
{
	bevel::Form::Row("Volume", kPanelControlColumn);
	int step = static_cast<int>(std::lround(settings.volume * kVolumeSteps));
	if (_volumeSlider.Render(step, kVolumeSteps + 1, step > 0 ? std::format("{} %", step) : "muted"))
		settings.volume = static_cast<float>(step) / kVolumeSteps;
}

void RadioPanel::DrawAudioLevel()
{
	const dsp::SignalLevel& level = _radio.AudioLevel();
	const float gain = RadioGain(_radio.Settings());
	bevel::Form::Row("Audio", kPanelControlColumn);
	_audioMeter.Render(ToMeter(gain * std::sqrt(level.power), kAudioMeterRange),
		ToMeter(gain * level.peak, kAudioMeterRange));
}

// "RDS · CITY FM · Morning show"
void RadioPanel::DrawRds()
{
	const std::string stationName = _radio.StationName();
	if (stationName.empty())
		return;
	std::string caption = "RDS · " + stationName;
	const std::string radioText = _radio.RadioText();
	if (!radioText.empty())
		caption += " · " + radioText;
	bevel::Form::Caption(caption.c_str());
}

void RadioPanel::DrawSettings()
{
	RadioSettings settings = _radio.Settings();
	DrawModeSettings(settings);
	DrawAutomaticGainSettings(settings);
	bevel::Form::Rule(kSettingsRuleMargin);
	DrawRecordingSettings(settings);
	bevel::Form::Rule(kSettingsRuleMargin);
	DrawRadioSettings(settings);
	bevel::Form::Rule(kSettingsRuleMargin);
	if (bevel::Form::ButtonRow("Kept per mode", _resetButton))
		ResetCurrentMode(settings);
	if (ImGui::IsItemHovered())
	{
		const char* agc = CurrentAgc(settings) ? ", its AGC too," : "";
		bevel::Tooltip(
			std::format("All settings of {}{} back to their defaults", ModeName(settings.mode), agc).c_str());
	}
	if (settings != _radio.Settings())
		_radio.SetSettings(settings);
}

void RadioPanel::DrawModeSettings(RadioSettings& settings)
{
	constexpr float kColumn = kSettingsControlColumn;
	switch (settings.mode)
	{
	case RadioMode::Wfm:
		bevel::Form::Section("WFM");
		ChoiceRow("De-emphasis", _wfmDeEmphasisKeys, kWfmDeEmphases, settings.wfm.deEmphasis, kColumn);
		bevel::Form::Info(kWfmDeEmphasisHelp);
		bevel::Form::Row("Stereo", kColumn);
		_stereoBox.Render(settings.wfm.stereo, settings.wfm.stereo ? "on" : "off");
		bevel::Form::Row("RDS", kColumn);
		_rdsBox.Render(settings.wfm.rds, settings.wfm.rds ? "on" : "off");
		break;
	case RadioMode::Nfm:
	{
		bevel::Form::Section("NFM");
		constexpr std::array<bool, 2> kDeEmphasis = {true, false};
		ChoiceRow("De-emphasis", _nfmDeEmphasisKeys, kDeEmphasis, settings.nfm.deEmphasis, kColumn);
		bevel::Form::Info(kNfmDeEmphasisHelp);
		DrawToneSquelch(settings);
		bevel::Form::Row("Sub-audio", kColumn);
		_subAudioBox.Render(settings.nfm.cutSubAudio, "cut below 300 Hz");
		break;
	}
	case RadioMode::Am:
	{
		bevel::Form::Section("AM");
		constexpr std::array<AmDetector, 2> kDetectors = {AmDetector::Envelope, AmDetector::Sync};
		ChoiceRow("Detector", _amDetectorKeys, kDetectors, settings.am.detector, kColumn);
		DrawNoiseBlanker(settings.am.noiseBlanker);
		DrawNotch(settings.am.autoNotch);
		break;
	}
	case RadioMode::Usb:
	case RadioMode::Lsb:
	{
		bevel::Form::Section("USB / LSB");
		DrawNoiseBlanker(settings.ssb.noiseBlanker);
		DrawNotch(settings.ssb.autoNotch);
		constexpr std::array<NoiseReduction, 3> kReductions = {
			NoiseReduction::Off, NoiseReduction::Low, NoiseReduction::High};
		ChoiceRow("Noise", _noiseReductionKeys, kReductions, settings.ssb.noiseReduction, kColumn);
		break;
	}
	case RadioMode::Cw:
		bevel::Form::Section("CW");
		ChoiceRow("Pitch", _cwPitchKeys, kCwPitches, settings.cw.pitch, kColumn);
		ImGui::SameLine();
		bevel::Form::Caption("Hz");
		bevel::Form::Row("Peak filter", kColumn);
		_peakFilterBox.Render(settings.cw.peakFilter, settings.cw.peakFilter ? "on" : "off");
		DrawNoiseBlanker(settings.cw.noiseBlanker);
		break;
	}
}

// Only in AM, SSB and CW: the audio of FM doesn't depend on the strength of the signal
void RadioPanel::DrawAutomaticGainSettings(RadioSettings& settings)
{
	AgcSettings* agc = CurrentAgc(settings);
	if (!agc)
		return;
	const RadioMode mode = settings.mode;
	bevel::Form::Rule(kSettingsRuleMargin);
	bevel::Form::Section("AGC");
	const std::optional<AgcSpeed> speed = AgcSpeedOf(mode, *agc);
	const uint32_t onMask = speed ? 1u << static_cast<int>(*speed) : 0;
	const int picked = bevel::Form::KeyRow("Speed", _agcKeys, onMask, kSettingsControlColumn);
	if (picked >= 0)
		SetAgcSpeed(mode, *agc, static_cast<AgcSpeed>(picked));
	const AgcPresets& presets = GetAgcPresets(mode);
	switch (_agcKeys.HoveredKey())
	{
	case static_cast<int>(AgcSpeed::Off):
		bevel::Tooltip("A fixed gain instead");
		break;
	case static_cast<int>(AgcSpeed::Slow):
		bevel::Tooltip(DescribeAgcPreset(presets.slow).c_str());
		break;
	case static_cast<int>(AgcSpeed::Fast):
		bevel::Tooltip(DescribeAgcPreset(presets.fast).c_str());
		break;
	default:
		break;
	}
	bevel::Form::Info(mode == RadioMode::Am ? kAmAgcHelp : mode == RadioMode::Cw ? kCwAgcHelp : kSsbAgcHelp);

	if (!agc->isOn)
	{
		AgcGainSliderRow("Gain", _agcGainSlider, 0, kHighestAgcGain, agc->fixedGain,
			"The same for every signal: a strong one can clip");
		return;
	}
	if (HasAgcHang(mode))
		AgcStopSliderRow("Hang", _agcHangSlider, kAgcHangs, agc->hang, FormatAgcHang(agc->hang),
			"How long the gain stays down after the signal weakens");
	AgcStopSliderRow("Decay", _agcDecaySlider, kAgcDecays, agc->decay, std::format("{:g} s", agc->decay),
		"How fast the gain rises again, as a time constant");
	AgcGainSliderRow("Max gain", _agcMaxGainSlider, kLowestAgcMaxGain, kHighestAgcGain, agc->maxGain,
		"Lower: the noise between signals stays quieter");
}

void RadioPanel::DrawToneSquelch(RadioSettings& settings)
{
	bevel::Form::Row("Tone squelch", kSettingsControlColumn);
	std::optional<double>& tone = settings.nfm.toneSquelch;
	const auto current = tone ? std::ranges::find(dsp::kCtcssTones, *tone) : dsp::kCtcssTones.end();
	int selected = current == dsp::kCtcssTones.end() ? 0 : static_cast<int>(current - dsp::kCtcssTones.begin()) + 1;
	if (_toneList.Render(selected, _toneOptions))
		tone = selected == 0 ? std::nullopt : std::optional(dsp::kCtcssTones[static_cast<size_t>(selected) - 1]);
}

void RadioPanel::DrawNoiseBlanker(bool& isOn)
{
	bevel::Form::Row("Blanker", kSettingsControlColumn);
	_blankerBox.Render(isOn, "noise blanker");
}

void RadioPanel::DrawNotch(bool& isOn)
{
	bevel::Form::Row("Notch", kSettingsControlColumn);
	_notchBox.Render(isOn, "auto");
}

void RadioPanel::DrawRecordingSettings(RadioSettings& settings)
{
	bevel::Form::Section("RECORDING");
	bevel::Form::Row("Format", kSettingsControlColumn);
	// FLAC comes later
	static const std::array<std::string, 1> kFormats = {"WAV · 48 kHz"};
	int format = 0;
	_formatList.Render(format, kFormats);
	_recordingRows.Render(_radio, settings.recordingFolder, _radio.DefaultRecordingFolder(), settings.recordingName,
		kDefaultRecordingName, kRadioNameFields, _host, kSettingsControlColumn);
	bevel::Form::Row("Squelch", kSettingsControlColumn);
	_whenOpenBox.Render(settings.recordOnlyWhenOpen, "record when open");
}

void RadioPanel::DrawRadioSettings(RadioSettings& settings)
{
	bevel::Form::Section("RADIO");
	bevel::Form::Row("Label", kSettingsControlColumn);
	_labelField.Render(settings.label, std::format("Radio {}", _radio.Number()).c_str());
	bevel::Form::Row("Snap to", kSettingsControlColumn);
	double& snap = CurrentModeSettings(settings).snapHz;
	const auto current = std::ranges::find(kSnapSteps, snap);
	int selected = current == kSnapSteps.end() ? 0 : static_cast<int>(current - kSnapSteps.begin());
	if (_snapList.Render(selected, _snapOptions))
		snap = kSnapSteps[static_cast<size_t>(selected)];
}

void RegisterRadio(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(RadioModule::Type());
	panels.Add(RadioModule::kTypeId, [](IModule& module, IPanelHost& host) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<RadioPanel>(static_cast<RadioModule&>(module), host);
	});
}

} // namespace modules
