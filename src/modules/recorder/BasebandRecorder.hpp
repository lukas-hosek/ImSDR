// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"
#include "modules/IRecordable.hpp"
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

// Records everything that the active source receives, as SigMF. There is exactly one.
class BasebandRecorder final : public IModule, public IRecordable
{
public:
	static constexpr std::string_view kTypeId = "baseband";

	explicit BasebandRecorder(const ModuleContext& context);

	// The active source. It has to outlive the recorder, or be replaced before. A recording of the one before is
	// finished, and REC released.
	void SetInput(IIqSource* source);
	const BasebandSettings& Settings() const { return _settings; }
	void SetSettings(const BasebandSettings& settings);

	// What would be recorded now. Without a sample rate, there is nothing to record.
	dsp::StreamInfo Stream() const;
	dsp::SampleFormat FileFormat() const { return RecordedFormat(_settings.format, Stream()); }
	const std::filesystem::path& DefaultRecordingFolder() const { return _defaultRecordingFolder; }

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override { return "Baseband"; }
	void Update() override;
	std::string SaveState() const override;
	std::expected<void, std::string> LoadState(std::string_view json, StateUse use) override;
	std::string ProposeBookmarkName() const override;
	IRecordable* AsRecordable() override { return this; }
	dsp::QueueHealth Health() const override { return _thread.Health().CombinedWith(_recording.Health()); }
	void Close() override;
	bool IsClosed() const override { return _thread.IsClosed() && _recording.IsClosed(); }

	bool CanRecord() const override { return Stream().sampleRate > 0; }
	void SetRecording(bool on) override;
	RecordingStatus GetRecordingStatus() const override { return _recording.Status(); }
	std::filesystem::path RecordingFolder() const override;
	void SetRecordingFolder(const std::filesystem::path& folder) override;

private:
	RecordingTarget Target() const;
	void SendControl();
	// Connected only while REC is on, so that the queue takes no memory otherwise
	void FollowRec();
	void Disconnect();

	const std::filesystem::path _defaultRecordingFolder;
	IIqSource* _source = nullptr;
	bool _isConnected = false;
	BasebandSettings _settings;
	RecordingSwitch _recording; // before the thread, which writes to it until it ends
	BasebandProcessor _processor;
	ProcessingThread _thread; // last, so that it ends before anything it uses
};

} // namespace modules
