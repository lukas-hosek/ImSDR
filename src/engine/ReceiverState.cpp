// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"
#include "modules/SettingsJson.hpp"

#include <algorithm>
#include <format>
#include <utility>

// What Receiver::SaveState() writes. The state of each module stays a text, so that one that can't be read doesn't
// take the others with it.

template <>
struct glz::meta<dsp::Converter::Mixing>
{
	using enum dsp::Converter::Mixing;
	static constexpr auto value =
		glz::enumerate("none", None, "sdrPlusLo", SdrPlusLo, "sdrMinusLo", SdrMinusLo, "loMinusSdr", LoMinusSdr);
};

namespace engine
{

using modules::StateUse;

// What the dials can show, in Hz. A converter can make the RF negative. Anything beyond is a damaged file.
constexpr double kHighestSavedFrequency = 99'999'999'999;

struct SavedSource
{
	std::string type;
	std::string device;
	glz::raw_json settings;
};

struct SavedDemodulator
{
	std::string type;
	int number = 1;
	double frequency = 0; // Hz, RF, as of the recorder's slice
	bool isSelected = false;
	glz::raw_json settings;
};

struct SavedRecorder
{
	double sliceFrequency = 0;
	bool isSelected = false;
	glz::raw_json settings;
};

struct SavedReceiver
{
	int version = 1;
	std::string activeSource;
	std::string activeDevice;
	std::vector<SavedSource> sources; // all that were ever active
	double tunerFrequency = 100e6; // Hz, of the SDR
	glz::raw_json converter;
	std::vector<SavedDemodulator> demodulators;
	SavedRecorder recorder;
};

// Notes what the module can't use
static void LoadModuleState(modules::IModule& module, const glz::raw_json& settings, std::vector<std::string>& problems)
{
	// Nothing was saved
	if (settings.str.empty())
		return;
	if (const std::expected<void, std::string> result = module.LoadState(settings.str, StateUse::Session); !result)
		problems.push_back(std::format("The settings of {} can't be read: {}", module.Label(), result.error()));
}

static double LimitSavedFrequency(double hz) { return std::clamp(hz, -kHighestSavedFrequency, kHighestSavedFrequency); }

std::string Receiver::SaveState() const
{
	SavedReceiver saved = {
		.activeSource = _sourceId.typeId,
		.activeDevice = _sourceId.deviceId,
		.tunerFrequency = _tunerFrequency,
		.converter = {modules::SettingsToJson(_converter)},
		.recorder = {
			.sliceFrequency = _recorder.GetBand().center,
			.isSelected = _selected == &_recorder,
			.settings = {_recorder.SaveState()},
		},
	};
	saved.sources.push_back({_sourceId.typeId, _sourceId.deviceId, {_source->SaveState()}});
	for (const auto& [id, settings] : _savedSources)
	{
		// The active one may have been saved before it became active again
		if (id != _sourceId)
			saved.sources.push_back({id.typeId, id.deviceId, {settings}});
	}
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
	{
		const modules::ITunable* const tunable = demodulator->AsTunable();
		saved.demodulators.push_back({
			.type = std::string(demodulator->TypeId()),
			.number = demodulator->Number(),
			.frequency = tunable != nullptr ? tunable->GetBand().center : 0,
			.isSelected = _selected == demodulator.get(),
			.settings = {demodulator->SaveState()},
		});
	}
	return modules::SettingsToJson(saved);
}

std::vector<std::string> Receiver::LoadState(std::string_view json)
{
	const std::expected<SavedReceiver, std::string> saved = modules::SettingsFromJson<SavedReceiver>(json);
	if (!saved)
		return {std::format("The state of the modules can't be read: {}", saved.error())};
	std::vector<std::string> problems;

	if (const SourceId active{saved->activeSource, saved->activeDevice}; IsAvailable(active))
		SelectSource(active);
	for (const SavedSource& source : saved->sources)
	{
		const SourceId id{source.type, source.device};
		if (id == _sourceId)
			LoadModuleState(*_source, source.settings, problems);
		else if (!source.settings.str.empty())
			_savedSources[id] = source.settings.str;
	}

	if (!saved->converter.str.empty())
	{
		if (const std::expected converter = modules::SettingsFromJson<dsp::Converter>(saved->converter.str))
			_converter = {converter->mixing, std::clamp(converter->loFrequency, 0.0, kHighestSavedFrequency)};
		else
			problems.push_back(std::format("The converter can't be read: {}", converter.error()));
	}
	_tunerFrequency = std::clamp(saved->tunerFrequency, 0.0, kHighestSavedFrequency);
	if (IsSdr())
		Tune(_tunerFrequency);

	for (const SavedDemodulator& state : saved->demodulators)
	{
		modules::IDemodulator* const demodulator = CreateDemodulator(state.type, state.number);
		if (demodulator == nullptr)
		{
			problems.push_back(std::format("There is no demodulator of the type {}", state.type));
			continue;
		}
		LoadModuleState(*demodulator, state.settings, problems);
		if (modules::ITunable* const tunable = demodulator->AsTunable())
			tunable->SetCenter(LimitSavedFrequency(state.frequency), Converter());
		demodulator->SetInput(&_source->DspStream());
		if (state.isSelected)
			_selected = demodulator;
	}
	LoadModuleState(_recorder, saved->recorder.settings, problems);
	_recorder.SetCenter(LimitSavedFrequency(saved->recorder.sliceFrequency), Converter());
	if (saved->recorder.isSelected)
		_selected = &_recorder;
	return problems;
}

bool Receiver::IsAvailable(const SourceId& id) const
{
	const modules::ISourceProvider* const provider = FindProvider(id);
	if (provider == nullptr)
		return false;
	return std::ranges::contains(provider->Devices(), id.deviceId, &modules::SourceDevice::id);
}

} // namespace engine
