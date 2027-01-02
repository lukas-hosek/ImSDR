// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

namespace engine
{

using modules::SourceState;

static constexpr dsp::Converter kNoConverter;

template <class Module>
static void UpdateClosing(std::vector<std::unique_ptr<Module>>& modules)
{
	for (const std::unique_ptr<Module>& module : modules)
		module->Update();
}

template <class Module>
static void RemoveClosed(std::vector<std::unique_ptr<Module>>& modules)
{
	std::erase_if(modules, [](const auto& module) { return module->IsClosed(); });
}

Receiver::Receiver(const modules::ModuleRegistry& registry, modules::ModuleContext context, SourceId source)
	: _registry(registry), _context(std::move(context)), _sourceId(std::move(source)), _source(CreateSource(_sourceId)),
	  _recorder(_context), _selected(_source.get())
{
	if (!_source)
		throw std::invalid_argument(std::format("There is no source of the type {}", _sourceId.typeId));
	_recorder.SetInput(_source.get());
	if (IsSdr())
		Tune(_tunerFrequency);
}

modules::ISourceProvider* Receiver::FindProvider(const SourceId& id) const
{
	const auto& providers = _registry.Sources();
	const auto found = std::ranges::find_if(providers, [&id](const auto& provider)
	{
		return provider->TypeId() == id.typeId;
	});
	return found != providers.end() ? found->get() : nullptr;
}

std::unique_ptr<modules::IIqSource> Receiver::CreateSource(const SourceId& id)
{
	modules::ISourceProvider* const provider = FindProvider(id);
	return provider != nullptr ? provider->Create(_context, id.deviceId) : nullptr;
}

void Receiver::ConnectSpectrum(const base::Ref<dsp::StreamReader>& reader)
{
	if (_spectrumReader)
		_source->DspStream().Remove(*_spectrumReader);
	_spectrumReader = reader;
	if (_spectrumReader)
		_source->DspStream().Add(_spectrumReader);
}

void Receiver::SelectSource(const SourceId& id)
{
	if (_isClosing || id == _sourceId)
		return;
	std::unique_ptr<modules::IIqSource> next = CreateSource(id);
	if (!next)
		return;
	if (const auto saved = _savedSources.find(id); saved != _savedSources.end())
	{
		// It can only fail if the saved session is damaged. The source keeps its defaults then.
		static_cast<void>(next->LoadState(saved->second, modules::StateUse::Session));
	}

	_savedSources[_sourceId] = _source->SaveState();
	if (_spectrumReader)
	{
		_source->DspStream().Remove(*_spectrumReader);
		next->DspStream().Add(_spectrumReader);
	}
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
		demodulator->SetInput(&next->DspStream());
	_recorder.SetInput(next.get());
	if (_selected == _source.get())
		_selected = next.get();
	_source->Close();
	_closingSources.push_back(std::move(_source));
	_source = std::move(next);
	_sourceId = id;
	_isStartWaiting = false;
	if (IsSdr())
		Tune(_tunerFrequency);
	// They stay on their stations. Only the converter may be another one now.
	for (modules::ITunable* const tunable : Tunables())
		tunable->SetCenter(tunable->GetBand().center, Converter());
}

std::expected<void, std::string> Receiver::OpenFile(const SourceId& id, const std::filesystem::path& file)
{
	if (const modules::ISourceProvider* const provider = FindProvider(id))
	{
		if (std::expected<void, std::string> playable = provider->CheckFile(file); !playable)
			return playable;
	}
	SelectSource(id);
	modules::IFileSource* const player = _source->AsFileSource();
	if (player == nullptr || id != _sourceId || _isClosing)
		return {};
	// Like another source, another file ends a recording, and so its lock
	Stop();
	UpdateLock();
	player->OpenFile(file);
	return {};
}

void Receiver::Start()
{
	if (_isClosing)
		return;
	if (_source->GetStatus().state == SourceState::Stopping)
		_isStartWaiting = true;
	else
		_source->Start();
}

void Receiver::Stop()
{
	_isStartWaiting = false;
	_source->Stop();
}

bool Receiver::IsRunning() const
{
	const SourceState state = _source->GetStatus().state;
	return state == SourceState::Starting || state == SourceState::Running || _isStartWaiting;
}

modules::FrequencyRange Receiver::CenterRange() const
{
	if (!CanTune())
		return {CenterFrequency(), CenterFrequency()};
	const modules::FrequencyRange tunable = _source->GetTunableRange();
	const double halfSpan = _source->SampleRate() / 2;
	return {tunable.lowest + halfSpan, tunable.highest - halfSpan};
}

bool Receiver::CanTune() const
{
	// Not exactly the span, because both ends of the range are rounded
	constexpr double kTolerance = 1;
	return _source->GetTunableRange().Width() > _source->SampleRate() + kTolerance;
}

std::string Receiver::LockHolder() const
{
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
	{
		const modules::IRecordable* const recordable = demodulator->AsRecordable();
		if (recordable != nullptr && recordable->NeedsSdrLock())
			return demodulator->Label();
	}
	return _recorder.NeedsSdrLock() ? _recorder.Label() : std::string();
}

void Receiver::UpdateLock() { _source->SetLock(LockHolder()); }

void Receiver::TuneSdr(double centerHz)
{
	UpdateLock();
	if (!CanTune())
		return;
	const double previous = CenterFrequency();
	Tune(_converter.ToTuner(centerHz));
	// Only as far as the SDR really got
	if (_hasOffsetLock)
		ShiftBands(CenterFrequency() - previous);
}

const dsp::Converter& Receiver::Converter() const { return IsSdr() ? _converter : kNoConverter; }

void Receiver::SetConverter(const dsp::Converter& converter)
{
	UpdateLock();
	if (!CanTune())
		return;
	const dsp::Converter previous = std::exchange(_converter, converter);
	Tune(_tunerFrequency);
	for (modules::ITunable* const tunable : Tunables())
		tunable->SetCenter(converter.ToRf(previous.ToTuner(tunable->GetBand().center)), converter);
}

void Receiver::Tune(double tunerHz)
{
	// Whole Hz, because calculations with a high LO leave a tiny error, and any other frequency is a retune
	_source->Tune(std::round(tunerHz), _converter);
	// Another one if the SDR can't get there
	_tunerFrequency = TunerFrequency();
}

modules::FrequencyRange Receiver::Span() const
{
	const double halfSpan = _source->SampleRate() / 2;
	return {CenterFrequency() - halfSpan, CenterFrequency() + halfSpan};
}

std::vector<modules::ITunable*> Receiver::Tunables()
{
	std::vector<modules::ITunable*> tunables;
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
	{
		if (modules::ITunable* const tunable = demodulator->AsTunable())
			tunables.push_back(tunable);
	}
	tunables.push_back(&_recorder);
	return tunables;
}

void Receiver::ShiftBands(double byHz)
{
	for (modules::ITunable* const tunable : Tunables())
		tunable->SetCenter(tunable->GetBand().center + byHz, Converter());
}

const modules::DemodulatorType* Receiver::FindDemodulatorType(std::string_view typeId) const
{
	const std::span<const modules::DemodulatorType> types = _registry.Demodulators();
	const auto type = std::ranges::find(types, typeId, &modules::DemodulatorType::typeId);
	return type != types.end() ? &*type : nullptr;
}

modules::IDemodulator* Receiver::CreateDemodulator(std::string_view typeId, int number)
{
	const modules::DemodulatorType* const type = FindDemodulatorType(typeId);
	if (type == nullptr)
		return nullptr;
	const auto isTaken = [this, typeId](int number)
	{
		return std::ranges::any_of(_demodulators, [typeId, number](const auto& demodulator)
		{
			return demodulator->TypeId() == typeId && demodulator->Number() == number;
		});
	};
	if (number < 1 || isTaken(number))
	{
		number = 1;
		while (isTaken(number))
			++number;
	}
	_demodulators.push_back(type->create(_context, number));
	modules::IDemodulator* const demodulator = _demodulators.back().get();
	// Not used yet
	_demodulatorsByUse.insert(_demodulatorsByUse.begin(), demodulator);
	return demodulator;
}

modules::IDemodulator* Receiver::CreateNewDemodulator(std::string_view typeId)
{
	const modules::IDemodulator* const used = LastUsedDemodulator(typeId);
	const auto removed = _demodulatorDefaults.find(typeId);
	modules::IDemodulator* const demodulator = CreateDemodulator(typeId, 1);
	if (demodulator == nullptr)
		return nullptr;
	// What can't be read leaves the built-in defaults
	if (used != nullptr)
		static_cast<void>(demodulator->LoadState(used->SaveState(), modules::StateUse::NewModule));
	else if (removed != _demodulatorDefaults.end())
		static_cast<void>(demodulator->LoadState(removed->second, modules::StateUse::NewModule));
	return demodulator;
}

modules::IDemodulator* Receiver::AddDemodulator(std::string_view typeId)
{
	modules::IDemodulator* const demodulator = _isClosing ? nullptr : CreateNewDemodulator(typeId);
	if (demodulator == nullptr)
		return nullptr;
	if (modules::ITunable* const tunable = demodulator->AsTunable())
	{
		const double center = HasSpan() ? CenterFrequency() : tunable->GetBand().center;
		tunable->SetCenter(center, Converter());
	}
	demodulator->SetInput(&_source->DspStream());
	MakeSelected(*demodulator);
	return demodulator;
}

void Receiver::RemoveDemodulator(modules::IDemodulator& demodulator)
{
	const auto found = std::ranges::find(_demodulators, &demodulator, &std::unique_ptr<modules::IDemodulator>::get);
	if (found == _demodulators.end() || _isClosing)
		return;
	_demodulatorDefaults.insert_or_assign(std::string(demodulator.TypeId()), demodulator.SaveState());
	demodulator.Close();
	_closingDemodulators.push_back(std::move(*found));
	_demodulators.erase(found);
	std::erase(_demodulatorsByUse, &demodulator);
	if (_selected != &demodulator)
		return;
	if (_demodulators.empty())
		MakeSelected(*_source);
	else
		MakeSelected(*_demodulators.back());
}

void Receiver::Select(const modules::IModule& module)
{
	if (_isClosing)
		return;
	if (modules::IDemodulator* const demodulator = FindDemodulator(module))
		MakeSelected(*demodulator);
	else if (&module == _source.get())
		MakeSelected(*_source);
	else if (&module == &_recorder)
		MakeSelected(_recorder);
}

void Receiver::MakeSelected(modules::IModule& module)
{
	_selected = &module;
	if (modules::IDemodulator* const demodulator = FindDemodulator(module))
	{
		std::erase(_demodulatorsByUse, demodulator);
		_demodulatorsByUse.push_back(demodulator);
	}
}

modules::IDemodulator* Receiver::SelectedDemodulator() { return FindDemodulator(*_selected); }

modules::IDemodulator* Receiver::FindDemodulator(const modules::IModule& module) const
{
	const auto found = std::ranges::find_if(_demodulators, [&module](const auto& demodulator)
	{
		return demodulator.get() == &module;
	});
	return found != _demodulators.end() ? found->get() : nullptr;
}

modules::FrequencyRange Receiver::CenterRange(const modules::ITunable& tunable) const
{
	const modules::FrequencyRange range = _source->GetTunableRange();
	const modules::Band band = tunable.GetBand().Needed();
	return {band.NearestCenter(range.lowest, range), band.NearestCenter(range.highest, range)};
}

void Receiver::TuneBand(modules::ITunable& tunable, double centerHz)
{
	// Where it would have to be if the SDR stayed
	const double nearest = tunable.GetBand().Needed().NearestCenter(centerHz, Span());
	if (nearest != centerHz)
		TuneSdr(CenterFrequency() + centerHz - nearest);
	// The SDR may not have got that far
	MoveBand(tunable, centerHz);
}

void Receiver::TuneBandWithSdr(modules::ITunable& tunable, double centerHz)
{
	if (_hasOffsetLock)
		TuneSdr(CenterFrequency() + centerHz - tunable.GetBand().center);
	// The rest of the way, where the SDR can't get that far
	TuneBand(tunable, centerHz);
}

void Receiver::MoveBand(modules::ITunable& tunable, double centerHz)
{
	if (!HasSpan())
		return;
	tunable.SetCenter(tunable.GetBand().Needed().NearestCenter(centerHz, Span()), Converter());
	_tunedBand = tunable.GetBand();
}

void Receiver::SetBandEdge(modules::ITunable& tunable, modules::BandEdge edge, double offset)
{
	if (!HasSpan())
		return;
	const modules::FrequencyRange span = Span();
	const double center = tunable.GetBand().center;
	offset = std::clamp(offset, span.lowest - center, span.highest - center);
	tunable.SetEdge(edge, offset);
	// Otherwise the span rule would move the centre, and the next step of the drag would widen it again
	const modules::Band band = tunable.GetBand();
	const double excess = std::max({span.lowest - band.Lowest(), band.Highest() - span.highest, 0.0});
	if (excess > 0)
		tunable.SetEdge(edge, offset > 0 ? offset - excess : offset + excess);
}

void Receiver::KeepBandsInsideSpan()
{
	if (!HasSpan())
		return;
	for (modules::ITunable* const tunable : Tunables())
	{
		const modules::Band band = tunable->GetBand();
		const double center = band.Needed().NearestCenter(band.center, Span());
		if (center == band.center)
			continue;
		// A slice that isn't used doesn't show, so it would be a surprise at the edge. It waits in the middle.
		const bool isUnused = tunable == &_recorder && _recorder.AsTunable() == nullptr;
		tunable->SetCenter(isUnused ? CenterFrequency() : center, Converter());
	}
}

float Receiver::BufferFill() const
{
	float highest = std::max(SourceHealth().fill, _recorder.Health().fill);
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
		highest = std::max(highest, demodulator->Health().fill);
	return highest;
}

uint32_t Receiver::DroppedCount() const
{
	uint32_t count = SourceHealth().gaps + _recorder.Health().gaps;
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
		count += demodulator->Health().gaps;
	return count;
}

dsp::QueueHealth Receiver::SourceHealth() const
{
	dsp::QueueHealth health = _source->Health();
	const modules::SourceStatus status = _source->GetStatus();
	health.gaps += status.hardwareGaps;
	health.longestGap = std::max(health.longestGap, status.longestHardwareGap);
	return health;
}

void Receiver::Update()
{
	_source->Update();
	if (_isStartWaiting && _source->GetStatus().state != SourceState::Stopping)
	{
		_isStartWaiting = false;
		_source->Start();
	}

	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
		demodulator->Update();
	_recorder.Update();
	UpdateLock();
	KeepBandsInsideSpan();

	UpdateClosing(_closingSources);
	UpdateClosing(_closingDemodulators);
	RemoveClosed(_closingSources);
	// The last ones stay for FinishingRecordings()
	if (!_isClosing)
		RemoveClosed(_closingDemodulators);
}

void Receiver::Close()
{
	if (_isClosing)
		return;
	_isClosing = true;
	_isStartWaiting = false;
	_source->Close();
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _demodulators)
		demodulator->Close();
	_recorder.Close();

	// Afterwards: a file that was still being finished is hidden behind a new press of REC, until that is taken back
	const auto collect = [this](modules::IModule& module)
	{
		using State = modules::RecordingStatus::State;
		const modules::IRecordable* const recordable = module.AsRecordable();
		const State state = recordable != nullptr ? recordable->GetRecordingStatus().state : State::Off;
		if (state == State::Recording || state == State::Finishing)
			_finishingModules.push_back(&module);
	};
	for (const auto* const demodulators : {&_demodulators, &_closingDemodulators})
		std::ranges::for_each(*demodulators, [&collect](const auto& demodulator) { collect(*demodulator); });
	collect(_recorder);
}

std::vector<FinishingRecording> Receiver::FinishingRecordings() const
{
	std::vector<FinishingRecording> recordings;
	for (modules::IModule* const module : _finishingModules)
		recordings.push_back({module->Label(), module->AsRecordable()->GetRecordingStatus()});
	return recordings;
}

bool Receiver::IsClosed() const
{
	const auto isClosed = [](const auto& module) { return module->IsClosed(); };
	return _isClosing && _source->IsClosed() && std::ranges::all_of(_demodulators, isClosed) &&
		_recorder.IsClosed() && _closingSources.empty() && std::ranges::all_of(_closingDemodulators, isClosed);
}

} // namespace engine
