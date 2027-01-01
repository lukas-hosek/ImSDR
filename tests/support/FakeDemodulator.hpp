// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"
#include "modules/ITunable.hpp"
#include "modules/ModuleRegistry.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace test
{

// A demodulator that does nothing but remember. The test decides when it has closed, and what it records.
class FakeDemodulator final : public modules::IDemodulator, public modules::ITunable, public modules::IRecordable
{
public:
	FakeDemodulator(std::string_view typeId, int number) : _typeId(typeId), _number(number) { ++instanceCount; }
	~FakeDemodulator() override { --instanceCount; }

	static constexpr std::string_view kTypeId = "demodulator";
	static constexpr std::string_view kOtherTypeId = "other"; // a second kind, numbered on its own

	template <const std::string_view& typeId = kTypeId>
	static constexpr modules::DemodulatorType Type()
	{
		return {
			.typeId = typeId,
			.name = "Demodulator",
			.create = [](modules::ModuleContext&, int number) -> std::unique_ptr<modules::IDemodulator>
			{
				return std::make_unique<FakeDemodulator>(typeId, number);
			},
		};
	}

	std::string_view TypeId() const override { return _typeId; }
	std::string Label() const override { return "Demodulator"; }
	void Update() override { ++updateCount; }
	std::string SaveState() const override { return state; }
	std::expected<void, std::string> LoadState(std::string_view json, modules::StateUse use) override
	{
		state = json;
		stateUse = use;
		return {};
	}
	std::string ProposeBookmarkName() const override { return bookmarkName; }
	modules::ITunable* AsTunable() override { return isTunable ? this : nullptr; }
	modules::IRecordable* AsRecordable() override { return isRecordable ? this : nullptr; }
	dsp::QueueHealth Health() const override { return health; }
	void Close() override { isClosing = true; }
	bool IsClosed() const override { return isClosing && canClose; }
	int Number() const override { return _number; }
	std::string Title() const override { return std::format("DEMODULATOR {}", _number); }
	void SetInput(dsp::BlockStream* dspStream) override { input = dspStream; }
	modules::Band GetBand() const override { return band; }
	bool CanTune() const override { return canTune; }
	void SetCenter(double hz, const dsp::Converter& newConverter) override
	{
		if (!canTune)
			return;
		++tuneCount;
		band.center = hz;
		converter = newConverter;
	}
	double SnapStep() const override { return 1000; }
	bool CanSetEdges() const override { return true; }
	void SetEdge(modules::BandEdge edge, double offset) override
	{
		// Like the widest filter of a mode
		offset = std::clamp(offset, -widestEdge, widestEdge);
		if (hasMirroredEdges)
		{
			band.highEdge = std::abs(offset);
			band.lowEdge = -band.highEdge;
		}
		else
			(edge == modules::BandEdge::Low ? band.lowEdge : band.highEdge) = offset;
	}
	std::string ShortLabel() const override { return "FAKE"; }
	bool CanRecord() const override { return canRecord; }
	bool NeedsSdrLock() const override { return needsSdrLock; }
	void SetRecording(bool on) override { recordingPresses.push_back(on); }
	modules::RecordingStatus GetRecordingStatus() const override { return recording; }
	std::filesystem::path RecordingFolder() const override { return recordingFolder; }
	void SetRecordingFolder(const std::filesystem::path& folder) override { recordingFolder = folder; }
	std::vector<modules::RecordingMacro> RecordingMacros() const override { return {}; }

	static inline int instanceCount = 0;

	std::string state = "{}";
	std::optional<modules::StateUse> stateUse; // of the last state that was loaded
	std::string bookmarkName = "Fake station";
	modules::Band band = {.center = 50e6, .lowEdge = -100e3, .highEdge = 100e3};
	double widestEdge = 1e9;
	dsp::Converter converter;
	dsp::BlockStream* input = nullptr;
	dsp::QueueHealth health;
	bool isTunable = true;
	bool canTune = true;
	bool isRecordable = false;
	bool canRecord = true;
	bool needsSdrLock = false;
	modules::RecordingStatus recording;
	std::vector<bool> recordingPresses; // on or off
	std::filesystem::path recordingFolder;
	bool hasMirroredEdges = false; // as in AM and NFM
	int tuneCount = 0;
	int updateCount = 0;
	bool isClosing = false;
	bool canClose = false;

private:
	const std::string_view _typeId;
	const int _number;
};

} // namespace test
