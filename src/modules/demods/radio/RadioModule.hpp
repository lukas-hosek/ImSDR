// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"
#include "modules/ITunable.hpp"
#include "modules/ModuleRegistry.hpp"
#include "modules/ProcessingThread.hpp"
#include "modules/demods/radio/RadioProcessor.hpp"

namespace modules
{

// Makes radio signals audible. This half keeps the settings; the processor works with the samples.
class RadioModule final : public IDemodulator, public ITunable, public IRecordable
{
public:
	static constexpr std::string_view kTypeId = "radio";
	static constexpr DemodulatorType Type();

	RadioModule(ModuleContext& context, int number);
	~RadioModule() override; // waits for the thread, unless IsClosed() is already true

	const RadioSettings& Settings() const { return _control.settings; }
	void SetSettings(const RadioSettings& settings);
	// Before the volume. The peak is that since the Update() before. Zero while nothing is received.
	const dsp::SignalLevel& AudioLevel() const { return _audioLevel; }
	// Then the radio is silent
	bool IsSpanTooNarrow() const;
	// As of the last Update()
	const RadioStatus& Status() const { return _status; }
	// By RDS, without the spaces at the end. Empty while there is none.
	std::string StationName() const;
	std::string RadioText() const;

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override;
	void Update() override;
	std::string SaveState() const override;
	std::string SaveBookmarkState() const override;
	std::expected<void, std::string> LoadState(std::string_view json, StateUse use) override;
	std::string ProposeBookmarkName() const override;
	ITunable* AsTunable() override { return this; }
	IRecordable* AsRecordable() override { return this; }
	dsp::QueueHealth Health() const override { return _thread.Health().CombinedWith(_recording.Health()); }
	void Close() override;
	bool IsClosed() const override { return _thread.IsClosed() && _recording.IsClosed(); }

	int Number() const override { return _number; }
	std::string Title() const override;
	void SetInput(dsp::BlockStream* dspStream) override;

	Band GetBand() const override;
	void SetCenter(double hz, const dsp::Converter& converter) override;
	double SnapStep() const override { return CurrentModeSettings(Settings()).snapHz; }
	bool CanSetEdges() const override { return CanSetBandEdges(Settings().mode); }
	void SetEdge(BandEdge edge, double offset) override;
	std::string ShortLabel() const override { return ModeName(Settings().mode); }

	void SetRecording(bool on) override;
	RecordingStatus GetRecordingStatus() const override { return _recording.Status(); }
	std::filesystem::path RecordingFolder() const override;
	const std::filesystem::path& DefaultRecordingFolder() const { return _defaultRecordingFolder; }
	void SetRecordingFolder(const std::filesystem::path& folder) override;
	std::vector<RecordingMacro> RecordingMacros() const override;

private:
	void SendControl();
	RecordingTarget NextRecording() const;

	audio::Mixer& _mixer;
	const int _number;
	const std::filesystem::path _defaultRecordingFolder;
	RadioControl _control; // the main thread's copy
	dsp::SignalLevel _audioLevel;
	RadioStatus _status;

	const base::Ref<audio::MixerInput> _output;
	RecordingSwitch _recording; // before the thread, which writes to it until it ends
	RadioProcessor _processor;
	ProcessingThread _thread; // last, so that it ends before anything it uses
};

constexpr DemodulatorType RadioModule::Type()
{
	return {
		.typeId = kTypeId,
		.name = "Radio",
		.hint = "FM AM SSB CW",
		.create = [](ModuleContext& context, int number) -> std::unique_ptr<IDemodulator>
		{
			return std::make_unique<RadioModule>(context, number);
		},
	};
}

} // namespace modules
