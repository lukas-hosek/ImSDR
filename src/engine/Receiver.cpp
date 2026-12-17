// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace engine
{

using modules::SourceState;

static constexpr dsp::Converter kNoConverter;

Receiver::Receiver(const modules::ModuleRegistry& registry, modules::ModuleContext context, SourceId source)
	: _registry(registry), _context(std::move(context)), _sourceId(std::move(source)), _source(CreateSource(_sourceId))
{
	if (!_source)
		throw std::invalid_argument(std::format("There is no source of the type {}", _sourceId.typeId));
	if (IsSdr())
		Tune(_tunerFrequency);
}

std::unique_ptr<modules::IIqSource> Receiver::CreateSource(const SourceId& id)
{
	for (const std::unique_ptr<modules::ISourceProvider>& provider : _registry.Sources())
	{
		if (provider->TypeId() == id.typeId)
			return provider->Create(_context, id.deviceId);
	}
	return nullptr;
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
		// Can't fail: the same kind of source wrote it
		static_cast<void>(next->LoadState(saved->second, modules::StateUse::Session));
	}

	_savedSources[_sourceId] = _source->SaveState();
	if (_spectrumReader)
	{
		_source->DspStream().Remove(*_spectrumReader);
		next->DspStream().Add(_spectrumReader);
	}
	_source->Close();
	_closingModules.push_back(std::move(_source));
	_source = std::move(next);
	_sourceId = id;
	_isStartWaiting = false;
	if (IsSdr())
		Tune(_tunerFrequency);
}

void Receiver::OpenFile(const SourceId& id, const std::filesystem::path& file)
{
	SelectSource(id);
	modules::IFileSource* const player = _source->AsFileSource();
	if (player == nullptr || id != _sourceId || _isClosing)
		return;
	_isStartWaiting = false;
	player->OpenFile(file);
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

void Receiver::TuneSdr(double centerHz)
{
	if (CanTune())
		Tune(_converter.ToTuner(centerHz));
}

const dsp::Converter& Receiver::Converter() const { return IsSdr() ? _converter : kNoConverter; }

void Receiver::SetConverter(const dsp::Converter& converter)
{
	if (!CanTune())
		return;
	_converter = converter;
	Tune(_tunerFrequency);
}

void Receiver::Tune(double tunerHz)
{
	// Whole Hz, because calculations with a high LO leave a tiny error, and any other frequency is a retune
	_source->Tune(std::round(tunerHz), _converter);
	// Another one if the SDR can't get there
	_tunerFrequency = TunerFrequency();
}

float Receiver::BufferFill() const { return _source->Health().fill; }

uint32_t Receiver::DroppedCount() const { return _source->GetStatus().hardwareGaps + _source->Health().gaps; }

void Receiver::Update()
{
	_source->Update();
	if (_isStartWaiting && _source->GetStatus().state != SourceState::Stopping)
	{
		_isStartWaiting = false;
		_source->Start();
	}

	for (const std::unique_ptr<modules::IModule>& module : _closingModules)
		module->Update();
	std::erase_if(_closingModules, [](const auto& module) { return module->IsClosed(); });
}

void Receiver::Close()
{
	if (_isClosing)
		return;
	_isClosing = true;
	_isStartWaiting = false;
	_source->Close();
}

bool Receiver::IsClosed() const { return _isClosing && _source->IsClosed() && _closingModules.empty(); }

} // namespace engine
