// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"
#include "modules/ITunable.hpp"
#include "modules/ModuleRegistry.hpp"
#include "modules/ProcessingThread.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptProcessor.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptSettings.hpp"

#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace modules
{

// Receives the AHRPT signal of the Metop satellites, and records its frames as CADU
class MetopAhrptModule final : public IDemodulator, public ITunable, public IRecordable
{
public:
	static constexpr std::string_view kTypeId = "metop-ahrpt";
	static constexpr DemodulatorType Type();

	MetopAhrptModule(ModuleContext& context, int number);

	const MetopAhrptSettings& Settings() const { return _settings; }
	void SetSettings(const MetopAhrptSettings& settings);
	// As of the last Update()
	const MetopAhrptStatus& Status() const { return _status; }

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override;
	void Update() override;
	std::string SaveState() const override;
	std::string SaveBookmarkState() const override;
	std::expected<void, std::string> LoadState(std::string_view json, StateUse use) override;
	std::string ProposeBookmarkName() const override;
	ITunable* AsTunable() override { return this; }
	IRecordable* AsRecordable() override { return this; }
	dsp::QueueHealth Health() const override;
	void Close() override;
	bool IsClosed() const override { return _thread.IsClosed() && _recording.IsClosed(); }

	int Number() const override { return _number; }
	std::string Title() const override; // with its number, if it isn't the first one
	void SetInput(dsp::BlockStream* dspStream) override;

	Band GetBand() const override;
	void SetCenter(double hz, const dsp::Converter& converter) override;
	bool CanTune() const override { return !NeedsSdrLock(); }
	double SnapStep() const override { return _settings.snapHz; }
	bool CanSetEdges() const override { return false; }
	void SetEdge(BandEdge, double) override {}
	std::string ShortLabel() const override { return kMetopAhrptName; }

	void SetRecording(bool on) override;
	RecordingStatus GetRecordingStatus() const override { return _recording.Status(); }
	std::filesystem::path RecordingFolder() const override;
	const std::filesystem::path& DefaultRecordingFolder() const { return _defaultRecordingFolder; }
	void SetRecordingFolder(const std::filesystem::path& folder) override;
	std::vector<RecordingMacro> RecordingMacros() const override;
	// From the press of REC on, also while there is no signal yet
	bool NeedsSdrLock() const override;

private:
	void SendControl();
	RecordingTarget NextRecording() const;

	const int _number;
	const std::filesystem::path _defaultRecordingFolder;
	MetopAhrptSettings _settings;
	MetopAhrptControl _control; // the main thread's copy
	MetopAhrptStatus _status;
	const dsp::BlockStream* _input = nullptr;

	RecordingSwitch _recording; // before the thread, which writes to it until it ends
	MetopAhrptProcessor _processor;
	ProcessingThread _thread; // last, so that it ends before anything it uses
};

constexpr DemodulatorType MetopAhrptModule::Type()
{
	return {
		.typeId = kTypeId,
		.name = kMetopAhrptName,
		.hint = "to CADU",
		.create = [](ModuleContext& context, int number) -> std::unique_ptr<IDemodulator>
		{
			return std::make_unique<MetopAhrptModule>(context, number);
		},
	};
}

} // namespace modules
