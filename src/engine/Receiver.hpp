// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Bookmark.hpp"
#include "engine/ConverterPreset.hpp"
#include "modules/ITunable.hpp"
#include "modules/ModuleRegistry.hpp"
#include "modules/recorder/BasebandRecorder.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine
{

// Which source: its kind, and which device of that kind
struct SourceId
{
	std::string typeId; // of the ISourceProvider
	std::string deviceId; // of the SourceDevice

	auto operator<=>(const SourceId&) const = default;
};

// While the receiver closes
struct FinishingRecording
{
	std::string label; // of its module
	modules::RecordingStatus status;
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
	// Makes a source that plays files the active one, and gives it this file. If it can't play the file, nothing
	// changes, and the error tells the user why.
	std::expected<void, std::string> OpenFile(const SourceId& id, const std::filesystem::path& file);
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
	bool CanTune() const; // neither with a file nor while the SDR is locked
	void TuneSdr(double centerHz); // or as near as the SDR gets
	// While it is on, tuning the SDR moves the demodulators and the slice along, so that they keep their distance from
	// its centre. With a file it has no effect.
	void SetOffsetLock(bool isOn) { _hasOffsetLock = isOn; }
	bool HasOffsetLock() const { return _hasOffsetLock; }
	const dsp::Converter& Converter() const; // the one in use
	// The tuner stays where it is, only the RF changes: that of the SDR and of everything tuned inside its span
	void SetConverter(const dsp::Converter& converter);
	// To pick one from. They are kept with the receiver's state.
	engine::ConverterPresets& ConverterPresets() { return _converterPresets; }
	// The label of a module that records and needs samples without interruptions. Until it is done, nothing can change
	// the frequency, the sample rate or the converter. Empty if there is none.
	std::string LockHolder() const;

	// Adds one of the given kind in the middle of the span and selects it. It gets the lowest number that no other one
	// of its kind has, and the settings that the last one hands on. Null if the registry doesn't know the kind.
	modules::IDemodulator* AddDemodulator(std::string_view typeId);
	// What it has begun is finished in the background
	void RemoveDemodulator(modules::IDemodulator& demodulator);
	std::span<const std::unique_ptr<modules::IDemodulator>> Demodulators() const { return _demodulators; }
	// Records what the active source receives
	modules::BasebandRecorder& Recorder() { return _recorder; }
	const modules::BasebandRecorder& Recorder() const { return _recorder; }

	// The selected module is the active source, a demodulator or the recorder. A new demodulator is selected; when the
	// selected one is removed, the last one that is left is, or the source.
	void Select(const modules::IModule& module);
	bool IsSelected(const modules::IModule& module) const { return &module == _selected; }
	modules::IModule& Selected() { return *_selected; }
	modules::IDemodulator* SelectedDemodulator(); // null while another module is selected

	bool HasSpan() const { return _source->SampleRate() > 0; } // not without a file
	// Where the centre of a module's band can be, with the SDR following it
	modules::FrequencyRange CenterRange(const modules::ITunable& tunable) const;
	// If the band doesn't fit into the span there, the SDR is tuned just as far as it takes
	void TuneBand(modules::ITunable& tunable, double centerHz);
	// For going to a signal, with a click in the spectrum or a bookmark: with the offset lock on, the SDR moves by as
	// much as the band, to keep the distance between them. Otherwise the same as TuneBand().
	void TuneBandWithSdr(modules::ITunable& tunable, double centerHz);
	// For dragging in the spectrum: the SDR stays, and the band stops at the edge of the span
	void MoveBand(modules::ITunable& tunable, double centerHz);
	// Where one of these three or a bookmark has put a band since the last call, for the view to follow it. A band that
	// only moved along with the SDR, or because it had to stay inside the span, doesn't count.
	std::optional<modules::Band> TakeTunedBand() { return std::exchange(_tunedBand, std::nullopt); }
	// The edge stops at the edge of the span too, also where the module moves the other edge with it
	void SetBandEdge(modules::ITunable& tunable, modules::BandEdge edge, double offset);

	// Of the selected module: a demodulator, the recorder's slice, or else only where the SDR is. None without a file.
	std::optional<Bookmark> ProposeBookmark() const;
	BookmarkObstacle ObstacleTo(const Bookmark& bookmark) const;
	// If nothing is in its way. A demodulator's goes to the one of its kind that was selected last, or to a new one. If
	// the band lies outside of the span, the SDR is tuned just as far as it takes. With the offset lock on, it moves
	// along with every band that was in the spectrum before.
	void Apply(const Bookmark& bookmark);

	// For the status bar, since the source started
	float BufferFill() const; // of the fullest queue, 0 to 1
	uint32_t DroppedCount() const; // how many times samples were lost, not how many samples
	// With the gaps of the hardware counted in. Samples lost there or in the source's queue are missing for every
	// module, but count once, for the source.
	dsp::QueueHealth SourceHealth() const;

	// All modules with their settings, and what everything is tuned to, as JSON
	std::string SaveState() const;
	// For a new receiver. What can't be read keeps its default, and the result says what and why. A source that isn't
	// there leaves the one that is active, but keeps its settings.
	std::vector<std::string> LoadState(std::string_view json);

	// Once per frame, before the UI is drawn
	void Update();

	// Stops everything and finishes it in the background. From then on, nothing can be started or selected.
	void Close();
	bool IsClosing() const { return _isClosing; }
	// The recordings that Close() has found unfinished, also of removed modules. They stay here when they are done.
	std::vector<FinishingRecording> FinishingRecordings() const;
	bool IsClosed() const;

private:
	modules::ISourceProvider* FindProvider(const SourceId& id) const; // null if there is none
	std::unique_ptr<modules::IIqSource> CreateSource(const SourceId& id);
	bool IsAvailable(const SourceId& id) const; // such as a device that is plugged in
	bool IsSdr() const { return _source->AsFileSource() == nullptr; }
	void Tune(double tunerHz);
	// Before anything that the lock refuses, as a module may have begun to need it since the last frame
	void UpdateLock();
	modules::FrequencyRange Span() const;
	// Null if the registry doesn't know the kind. Another number if this one is taken.
	modules::IDemodulator* CreateDemodulator(std::string_view typeId, int number);
	// With what it takes over from the one of its kind that was selected last, or else from the one removed last
	modules::IDemodulator* CreateNewDemodulator(std::string_view typeId);
	// Of the demodulators and the recorder. The recorder's slice is here also while it records the whole span.
	std::vector<modules::ITunable*> Tunables();
	void ShiftBands(double byHz);
	const modules::DemodulatorType* FindDemodulatorType(std::string_view typeId) const; // null if there is none
	modules::IDemodulator* FindDemodulator(const modules::IModule& module) const; // null if it isn't one
	modules::IDemodulator* LastUsedDemodulator(std::string_view typeId) const; // null if there is none
	void MakeSelected(modules::IModule& module);
	// wasInSpectrum: if not, its band has no distance from the SDR's centre yet that the offset lock could keep
	void ApplyTo(modules::IModule& module, const Bookmark& bookmark, bool wasInSpectrum);
	void KeepBandsInsideSpan();

	const modules::ModuleRegistry& _registry;
	modules::ModuleContext _context;
	std::map<SourceId, std::string> _savedSources; // the states of those that aren't active

	SourceId _sourceId;
	std::unique_ptr<modules::IIqSource> _source;
	// Of the SDR, also while a file is played
	double _tunerFrequency = 100e6;
	dsp::Converter _converter;
	engine::ConverterPresets _converterPresets;
	bool _hasOffsetLock = false;
	bool _isStartWaiting = false; // until the source has stopped
	std::vector<std::unique_ptr<modules::IIqSource>> _closingSources;
	bool _isClosing = false;
	std::vector<modules::IModule*> _finishingModules; // with a recording, when Close() was called

	// Below the sources, as they may hold their blocks
	base::Ref<dsp::StreamReader> _spectrumReader;
	std::vector<std::unique_ptr<modules::IDemodulator>> _demodulators;
	std::vector<std::unique_ptr<modules::IDemodulator>> _closingDemodulators;
	std::map<std::string, std::string, std::less<>> _demodulatorDefaults; // by kind, the state of the one removed last
	modules::BasebandRecorder _recorder;
	modules::IModule* _selected; // never null
	std::vector<modules::IDemodulator*> _demodulatorsByUse; // the one that was selected last is at the end
	std::optional<modules::Band> _tunedBand; // until it is taken
};

} // namespace engine
