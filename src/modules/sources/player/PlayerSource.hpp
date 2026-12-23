// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/TripleBuffer.hpp"
#include "io/BasebandReader.hpp"
#include "modules/IIqSource.hpp"
#include "modules/SourcePipeline.hpp"
#include "modules/sources/player/FileEnvelope.hpp"

#include <atomic>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <thread>

namespace modules
{

// What the user says about a file whose metadata is wrong. Unset: as the metadata says.
struct FileOverrides
{
	std::optional<dsp::SampleFormat> format;
	std::optional<double> sampleRate; // Hz
	std::optional<double> centerFrequency; // Hz, RF

	bool IsEmpty() const { return !format && !sampleRate && !centerFrequency; }
	bool operator==(const FileOverrides& other) const = default;
};

struct PlayerSettings
{
	int version = 1;
	std::filesystem::path file; // empty: none
	FileOverrides overrides; // forgotten when a file is opened
	IqCorrections corrections; // the same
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
	// For a sample rate given by the user
	static constexpr double kMinSampleRate = 1e3;
	static constexpr double kMaxSampleRate = 100e6;

	PlayerSource();

	const PlayerSettings& Settings() const { return _settings; }
	// Another file, overrides or decimation are ignored while the source is locked
	void SetSettings(const PlayerSettings& settings);
	// What the file says it holds, and what is played with the overrides. Null without a file that can be played.
	const io::SigMfMetadata* FileMetadata() const { return _reader ? &_fileMetadata : nullptr; }
	const io::SigMfMetadata* PlayedMetadata() const { return _reader ? &_reader->Metadata() : nullptr; }
	const std::string& LockHolder() const { return _lockHolder; }
	// Not if the file's images are gone already, or if it is a slice: they were mirrored around another centre
	bool CanBalance() const;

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
	dsp::StreamInfo RecordStreamInfo() const override;
	void SetLock(std::string_view holder) override { _lockHolder = holder; }
	std::string DescribeHardware(IqStreamKind stream) const override;
	dsp::BlockStream& DspStream() override { return _pipeline.DspStream(); }
	dsp::BlockStream& RecordStream() override { return _pipeline.RecordStream(); }

	IFileSource* AsFileSource() override { return this; }
	const std::filesystem::path& File() const override { return _settings.file; }
	void OpenFile(const std::filesystem::path& file) override; // ignored while the source is locked

	ITransport* Transport() override { return _reader ? this : nullptr; }
	double Duration() const override;
	double Position() const override;
	void Seek(double seconds) override;
	std::span<const float> Envelope() const override { return _envelope.Levels(); }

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
		uint32_t jumpId = 0; // the last jump that is done
		uint64_t position = 0; // the next sample
		bool hasFailed = false;
	};

	uint64_t PositionSample() const;
	void SendControl();
	void ChangeFile();
	void ReadFile();
	// Only while the playing thread doesn't use the reader
	void ApplyOverrides();
	void ApplyCorrections();
	dsp::StreamInfo RawStreamInfo() const; // only with a file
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
	bool _isRestarting = false; // the run ends only to begin again with other settings
	bool _hasNewFile = false; // to be opened once the old one is no longer played
	uint64_t _stoppedPosition = 0; // while nothing is played
	Control _control; // the main thread's copy

	// While a run is going, only the playing thread reads the samples. The rest of it changes only between runs.
	std::optional<io::BasebandReader> _reader;
	io::SigMfMetadata _fileMetadata; // as the file says
	int _blockSamples = 0;
	base::TripleBuffer<Control> _controlToThread;
	base::TripleBuffer<Progress> _progress;
	std::atomic<dsp::RunEnd> _runEnd = dsp::RunEnd::Stopped;
	uint64_t _sentSamples = 0; // playing thread only

	FileEnvelope _envelope;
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
