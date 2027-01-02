// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"
#include "modules/IRecordable.hpp"
#include "modules/ITunable.hpp"
#include "modules/ProcessingThread.hpp"
#include "modules/RecordingSwitch.hpp"
#include "modules/recorder/BasebandProcessor.hpp"
#include "modules/recorder/BasebandSettings.hpp"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace modules
{

// Records what the active source receives as SigMF: the whole span, or a slice of it that is tuned like a radio. There
// is exactly one.
class BasebandRecorder final : public IModule, public ITunable, public IRecordable
{
public:
	static constexpr std::string_view kTypeId = "baseband";

	explicit BasebandRecorder(const ModuleContext& context);

	// The active source. It has to outlive the recorder, or be replaced before. A recording of the one before is
	// finished, and REC released.
	void SetInput(IIqSource* source);
	const BasebandSettings& Settings() const { return _settings; }
	// The capture mode, the width and the format stay as they are while it records, see NeedsSdrLock()
	void SetSettings(const BasebandSettings& settings);

	// What would be recorded now. Without a sample rate, there is nothing to record.
	dsp::StreamInfo Stream() const;
	// Whether the file would get the samples as the source has received them
	bool IsAsReceived() const;
	dsp::SampleFormat FileFormat() const { return RecordedFormat(_settings.format, Stream(), IsAsReceived()); }
	bool IsSliceTooWide() const; // for the span: then it can't be recorded
	const std::filesystem::path& DefaultRecordingFolder() const { return _defaultRecordingFolder; }

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override { return "Baseband"; }
	void Update() override;
	std::string SaveState() const override;
	std::string SaveBookmarkState() const override;
	std::expected<void, std::string> LoadState(std::string_view json, StateUse use) override;
	std::string ProposeBookmarkName() const override;
	ITunable* AsTunable() override { return IsSlice() ? this : nullptr; }
	IRecordable* AsRecordable() override { return this; }
	dsp::QueueHealth Health() const override;
	void Close() override;
	bool IsClosed() const override { return _thread.IsClosed() && _recording.IsClosed(); }

	// The slice. It has its place in the span also while the whole span is recorded, where AsTunable() is null.
	Band GetBand() const override;
	void SetCenter(double hz, const dsp::Converter& converter) override;
	bool CanTune() const override { return !NeedsSdrLock(); }
	double SnapStep() const override { return kSliceSnapStep; }
	bool CanSetEdges() const override { return false; }
	void SetEdge(BandEdge, double) override {}
	std::string ShortLabel() const override { return "IQ"; }

	bool CanRecord() const override { return Stream().sampleRate > 0 && !IsSliceTooWide(); }
	void SetRecording(bool on) override;
	RecordingStatus GetRecordingStatus() const override { return _recording.Status(); }
	std::filesystem::path RecordingFolder() const override;
	void SetRecordingFolder(const std::filesystem::path& folder) override;
	std::vector<RecordingMacro> RecordingMacros() const override;
	// What the user has asked for decides, not how far the recording has got: there is no moment after the press of REC
	// in which something could still be changed. Armed, everything can be.
	bool NeedsSdrLock() const override;

private:
	// Hz: a raster that most VHF and UHF channels fit into
	static constexpr double kSliceSnapStep = 25'000;

	bool IsSlice() const { return _settings.capture == BasebandCapture::Slice; }
	RecordingTarget Target() const;
	void SendControl();
	// The stream to record, only while REC is on, so that the queue takes no memory otherwise
	dsp::BlockStream* WantedInput() const;
	void FollowRec();
	void Disconnect();

	const std::filesystem::path _defaultRecordingFolder;
	IIqSource* _source = nullptr;
	dsp::BlockStream* _input = nullptr; // of the source, that the thread reads
	uint32_t _runId = 0; // of the source
	dsp::QueueHealth _earlierLosses; // in the queue, when REC was on before in this run
	BasebandSettings _settings;
	double _sliceCenter = 0; // Hz, RF
	dsp::Converter _converter; // that it was calculated with
	RecordingSwitch _recording; // before the thread, which writes to it until it ends
	BasebandProcessor _processor;
	ProcessingThread _thread; // last, so that it ends before anything it uses
};

} // namespace modules
