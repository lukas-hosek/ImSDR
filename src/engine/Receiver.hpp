// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace engine
{

// Which source: its kind, and which device of that kind
struct SourceId
{
	std::string typeId;   // of the ISourceProvider
	std::string deviceId; // of the SourceDevice

	auto operator<=>(const SourceId&) const = default;
};

// Owns the modules, and does everything that involves more than one of them. All methods are for the main thread and
// return at once.
class Receiver final
{
public:
	// There is always an active source, at first the given one. The registry has to know its kind.
	Receiver(const modules::ModuleRegistry& registry, modules::ModuleContext context, SourceId source);

	// The spectrum shows whichever source is active. Unless the receiver is closed before, its reader has to let go of
	// all blocks before the receiver is destroyed.
	void ConnectSpectrum(const base::Ref<dsp::StreamReader>& reader);

	// The new source doesn't start by itself. Every device keeps its settings while another one is active.
	void SelectSource(const SourceId& id);
	// Makes a source that plays files the active one, and gives it this file
	void OpenFile(const SourceId& id, const std::filesystem::path& file);
	const SourceId& ActiveSource() const { return _sourceId; }
	modules::IIqSource& Source() { return *_source; }
	const modules::IIqSource& Source() const { return *_source; }

	// The Play key. A start while the source is still busy with stopping follows as soon as it can.
	void Start();
	void Stop();
	bool IsRunning() const; // or about to run

	// The SDR keeps its frequency and its converter while a file is played. The file can't be tuned and uses no
	// converter, because it stores the RF.
	double CenterFrequency() const { return _source->CenterFrequency(); } // Hz, RF
	double TunerFrequency() const { return Converter().ToTuner(CenterFrequency()); }
	modules::FrequencyRange CenterRange() const; // where the centre frequency can be
	bool CanTune() const;                        // neither with a file nor while the SDR is locked
	void TuneSdr(double centerHz);               // or as near as the SDR gets
	const dsp::Converter& Converter() const;     // the one in use
	// The tuner stays where it is, only the RF changes
	void SetConverter(const dsp::Converter& converter);

	// For the status bar, since the source started
	float BufferFill() const;        // of the fullest queue, 0 to 1
	uint32_t DroppedCount() const; // how many times samples were lost, not how many samples

	// Once per frame, before the UI is drawn
	void Update();

	// Stops everything and finishes it in the background. From then on, nothing can be started or selected.
	void Close();
	bool IsClosed() const;

private:
	std::unique_ptr<modules::IIqSource> CreateSource(const SourceId& id);
	bool IsSdr() const { return _source->AsFileSource() == nullptr; }
	void Tune(double tunerHz);

	const modules::ModuleRegistry& _registry;
	modules::ModuleContext _context;
	std::map<SourceId, std::string> _savedSources; // the states of those that aren't active

	SourceId _sourceId;
	std::unique_ptr<modules::IIqSource> _source;
	// Of the SDR, also while a file is played
	double _tunerFrequency = 100e6;
	dsp::Converter _converter;
	bool _isStartWaiting = false; // until the source has stopped
	std::vector<std::unique_ptr<modules::IModule>> _closingModules;
	bool _isClosing = false;

	base::Ref<dsp::StreamReader> _spectrumReader; // below the sources, as it may hold their blocks
};

} // namespace engine
