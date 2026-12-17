// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/TripleBuffer.hpp"
#include "io/SigMfReader.hpp"
#include "modules/IIqSource.hpp"
#include "modules/SourcePipeline.hpp"

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

namespace modules
{

struct PlayerSettings
{
	int version = 1;
	std::filesystem::path file; // empty: none
	int decimation = 1;
	bool loop = true;

	bool operator==(const PlayerSettings& other) const = default;
};

// Plays a SigMF recording as if it was being received now. It can't be tuned: the file says what its RF is.
class PlayerSource final : public IIqSource, public IFileSource, public ITransport
{
public:
	static constexpr std::string_view kTypeId = "player";
	static constexpr int kMaxDecimation = 16;

	PlayerSource();

	const PlayerSettings& Settings() const { return _settings; }
	// Another file or decimation is ignored while the source is locked
	void SetSettings(const PlayerSettings& settings);
	// What the file holds, null without one that can be played
	const io::SigMfMetadata* FileMetadata() const { return _reader ? &_reader->Metadata() : nullptr; }
	const std::string& LockHolder() const { return _lockHolder; }

	std::string_view TypeId() const override { return kTypeId; }
	std::string Label() const override { return "Baseband player"; }
	void Update() override;
	std::string SaveState() const override;
	std::expected<void, std::string> LoadState(std::string_view json, StateUse use) override;
	std::string ProposeBookmarkName() const override;
	dsp::QueueHealth Health() const override { return _pipeline.Health(); }
	void Close() override;
	bool IsClosed() const override { return _isClosing && _pipeline.IsClosed(); }

	void Start() override;
	void Stop() override;
	SourceStatus GetStatus() const override { return _status; }
	FrequencyRange GetTunableRange() const override;
	void Tune(double, const dsp::Converter&) override {}
	double CenterFrequency() const override;
	double SampleRate() const override;
	void SetLock(std::string_view holder) override { _lockHolder = holder; }
	std::string DescribeHardware() const override;
	dsp::BlockStream& DspStream() override { return _pipeline.DspStream(); }
	dsp::BlockStream& RecordStream() override { return _pipeline.RecordStream(); }

	IFileSource* AsFileSource() override { return this; }
	const std::filesystem::path& File() const override { return _settings.file; }
	void OpenFile(const std::filesystem::path& file) override; // ignored while the source is locked

	ITransport* Transport() override { return _reader ? this : nullptr; }
	double Duration() const override;
	double Position() const override;
	void Seek(double seconds) override;

private:
	// To the playing thread
	struct Control
	{
		bool loop = true;
		uint32_t jumpId = 0; // a new one with every jump
		uint64_t jumpTarget = 0;
	};

	// From the playing thread
	struct Progress
	{
		uint32_t jumpId = 0;   // the last jump that is done
		uint64_t position = 0; // the next sample
		bool hasFailed = false;
	};

	uint64_t PositionSample() const;
	void SendControl();
	void ChangeFile();
	void ReadFile();
	void BeginRun();
	void RequestEnd(dsp::RunEnd end);

	void Play(std::stop_token stop, Progress progress);
	// Fills the block and returns how many samples it got. They continue at the file's start if it is looped.
	std::optional<int> ReadBlock(dsp::Block& block, uint64_t& position, const Control& control, bool hasJumped);
	dsp::BlockInfo DescribeBlock(uint64_t position, bool hasJumped) const;

	PlayerSettings _settings;
	std::string _lockHolder;
	SourceStatus _status;
	bool _isClosing = false;
	bool _isRestarting = false;         // the run ends only to begin again with another decimation
	bool _hasNewFile = false;           // to be opened once the old one is no longer played
	uint64_t _stoppedPosition = 0;      // while nothing is played
	Control _control;                   // the main thread's copy

	// While a run is going, only the playing thread reads the samples. The rest of it never changes.
	std::optional<io::SigMfReader> _reader;
	int _blockSamples = 0;
	base::TripleBuffer<Control> _controlToThread;
	base::TripleBuffer<Progress> _progress;
	std::atomic<dsp::RunEnd> _runEnd = dsp::RunEnd::Stopped;
	uint64_t _sentSamples = 0; // playing thread only

	SourcePipeline _pipeline;
	std::jthread _thread; // last, so that it ends before anything it uses
};

// Offers the player in the source picker. It has no devices, only itself.
class PlayerProvider final : public ISourceProvider
{
public:
	std::string_view TypeId() const override { return PlayerSource::kTypeId; }
	std::string_view Name() const override { return "Baseband player"; }
	bool PlaysFiles() const override { return true; }
	std::vector<SourceDevice> Devices() const override { return {{.id = "", .label = "Baseband player"}}; }
	std::unique_ptr<IIqSource> Create(ModuleContext&, std::string_view) override;
};

} // namespace modules
