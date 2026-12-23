// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerSource.hpp"

#include "base/FrequencyText.hpp"
#include "base/Paths.hpp"
#include "base/Thread.hpp"
#include "modules/SettingsJson.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <mutex>
#include <stdexcept>

// The names of the formats in the player's JSON
template <>
struct glz::meta<dsp::SampleFormat>
{
	using enum dsp::SampleFormat;
	static constexpr auto value = glz::enumerate(Ci8, Cu8, Ci16, Cf32);
};

namespace modules
{

constexpr const char* kNoFile = "No file";
constexpr double kBlockSeconds = 0.008;
// If the disk or the computer stalls for longer, playing goes on from there. Catching up would flood the queues.
constexpr auto kMaxLag = std::chrono::milliseconds(50);

static std::string DescribeFile(const io::SigMfMetadata& metadata)
{
	const std::optional<std::chrono::system_clock::time_point>& time = metadata.captures[0].time;
	if (!time)
		return "File";
	const auto minute = std::chrono::floor<std::chrono::minutes>(*time);
	try
	{
		return std::format("File · recorded {:%F %H:%M}", std::chrono::zoned_time(std::chrono::current_zone(), minute));
	}
	catch (const std::runtime_error&) // the system has no time zones
	{
		return std::format("File · recorded {:%F %H:%M} UTC", minute);
	}
}

PlayerSource::PlayerSource() : _pipeline("player front-end")
{
	_status = {.state = SourceState::Unavailable, .device = kNoFile};
}

void PlayerSource::SetSettings(const PlayerSettings& settings)
{
	PlayerSettings next = settings;
	next.decimation = LimitDecimation(next.decimation, kMaxDecimation);
	if (next.editedValues)
	{
		double& sampleRate = next.editedValues->sampleRate;
		sampleRate = std::clamp(sampleRate, io::kLowestSampleRate, io::kHighestSampleRate);
	}
	if (!_lockHolder.empty())
	{
		next.file = _settings.file;
		next.editedValues = _settings.editedValues;
		next.decimation = _settings.decimation;
	}
	// Without the edited values, the file has to be read for its own
	const bool isNewFile = next.file != _settings.file || (_settings.editedValues && !next.editedValues);
	const bool isNewReading = next.editedValues != _settings.editedValues || next.decimation != _settings.decimation;
	_settings = next;
	_control.loop = _settings.loop;
	SendControl();
	// What a new file allows isn't known before it is read
	if (!isNewFile)
		ApplyCorrections();

	if (isNewFile)
		ChangeFile();
	else if (isNewReading && _status.state == SourceState::Running)
	{
		_isRestarting = true;
		RequestEnd(dsp::RunEnd::Restarting);
	}
	// While stopping, Update applies them once the run has ended
	else if (isNewReading && _status.state == SourceState::Stopped)
		ApplyEdits();
}

void PlayerSource::OpenFile(const std::filesystem::path& file)
{
	if (!_lockHolder.empty())
		return;
	// Also if it is the same file again: it may have changed on the disk, or couldn't be read before
	_settings.file = file;
	_settings.editedValues.reset();
	_settings.corrections = {};
	ChangeFile();
}

void PlayerSource::ChangeFile()
{
	_hasNewFile = true;
	Stop();
	if (_status.state == SourceState::Stopped || _status.state == SourceState::Unavailable)
		ReadFile();
}

void PlayerSource::ReadFile()
{
	_hasNewFile = false;
	_reader.reset();
	// Even if it is the same file: it may have changed
	_envelope.Clear();
	_stoppedPosition = 0;
	_status = {.state = SourceState::Unavailable, .device = kNoFile};
	if (_settings.file.empty())
		return;
	std::expected<io::BasebandReader, std::string> reader = io::BasebandReader::Open(_settings.file);
	if (!reader)
	{
		_status.error = std::string_view(reader.error());
		return;
	}
	_reader = std::move(*reader);
	_status.state = SourceState::Stopped;
	_status.device = std::string_view(DescribeFile(_reader->Metadata()));
	_status.error = std::string_view(_reader->MetadataProblem());
	ApplyEdits();
	ApplyCorrections();
}

bool PlayerSource::CanBalance() const
{
	return !_reader || (!IqCorrections::IsBalanced(_reader->Metadata().description) &&
		!_reader->Metadata().description.contains(kSliceDescription));
}

void PlayerSource::ApplyCorrections()
{
	if (!CanBalance())
		_settings.corrections.iqBalancer = false;
	_pipeline.SetCorrections(_settings.corrections);
}

FileValues PlayerSource::Values() const
{
	if (_settings.editedValues)
		return *_settings.editedValues;
	if (!_reader)
		return {};
	return {_reader->Metadata().format, _reader->Metadata().sampleRate, CenterFrequency()};
}

void PlayerSource::ApplyEdits()
{
	if (const std::optional<FileValues>& values = _settings.editedValues)
	{
		io::SigMfMetadata metadata = _reader->Metadata();
		metadata.origin = io::MetadataOrigin::Edited;
		metadata.format = values->format;
		metadata.sampleRate = values->sampleRate;
		for (io::SigMfCapture& capture : metadata.captures)
			capture.frequency = values->centerFrequency;
		_reader->Reinterpret(std::move(metadata));
	}
	_stoppedPosition = std::min(_stoppedPosition, _reader->SampleCount());
	// All decimations divide it, so that every block gives a whole number of samples
	const int samples = static_cast<int>(_reader->Metadata().sampleRate * kBlockSeconds);
	_blockSamples = std::max(1, samples / kMaxDecimation) * kMaxDecimation;
	_envelope.Measure(_settings.file, _reader->Metadata().format);
}

void PlayerSource::Start()
{
	if (_status.state != SourceState::Stopped || _isClosing)
		return;
	_status.error = {};
	// Possible where the edited values give a tiny file a larger kind of sample
	if (_reader->SampleCount() == 0)
	{
		_status.error = "The recording is empty";
		return;
	}
	if (_stoppedPosition >= _reader->SampleCount())
		_stoppedPosition = 0;
	BeginRun();
}

dsp::StreamInfo PlayerSource::RawStreamInfo() const
{
	const io::SigMfMetadata& metadata = _reader->Metadata();
	return {
		.format = metadata.format,
		.sampleRate = metadata.sampleRate,
		.maxBlockSamples = _blockSamples,
		.effectiveBits = EffectiveBits(metadata.format),
	};
}

dsp::StreamInfo PlayerSource::RecordStreamInfo() const
{
	if (!_reader)
		return {};
	return SourcePipeline::RecordStreamInfo(RawStreamInfo(), _settings.decimation);
}

void PlayerSource::BeginRun()
{
	_pipeline.BeginRun(RawStreamInfo(), _settings.decimation);
	_isRestarting = false;
	_runEnd = dsp::RunEnd::Stopped;
	_status.state = SourceState::Running;
	// With the number of the last jump, so that the thread notices one that follows at once
	_thread = std::jthread([this, position = _stoppedPosition, jumpId = _control.jumpId](std::stop_token stop)
	{
		Play(stop, {.jumpId = jumpId, .position = position});
	});
}

void PlayerSource::RequestEnd(dsp::RunEnd end)
{
	_runEnd = end;
	_pipeline.AnnounceEnd();
	_thread.request_stop();
}

void PlayerSource::Stop()
{
	_isRestarting = false;
	if (_status.state != SourceState::Running)
		return;
	RequestEnd(dsp::RunEnd::Stopped);
	_status.state = SourceState::Stopping;
}

void PlayerSource::Update()
{
	_progress.Fetch();
	const bool wasGoing = _status.state == SourceState::Running || _status.state == SourceState::Stopping;
	_pipeline.Update();
	if (wasGoing && _pipeline.CanBeginRun())
	{
		// The thread has sent the end of the run, so it is about to finish
		_thread.join();
		_progress.Fetch();
		_stoppedPosition = PositionSample();
		if (_progress.Get().hasFailed)
			_status.error = "The file can't be read";
		// Those that came while the thread was reading
		ApplyEdits();
		if (_isRestarting && !_progress.Get().hasFailed && _stoppedPosition < _reader->SampleCount())
			BeginRun();
		else
		{
			// Only matters to those that were told to expect another run
			_pipeline.CancelRestart();
			_status.state = SourceState::Stopped;
		}
	}
	if (_status.state == SourceState::Stopped)
	{
		if (_hasNewFile)
			ReadFile();
		if (_isClosing)
			_pipeline.Close();
	}
}

void PlayerSource::Close()
{
	_isClosing = true;
	_hasNewFile = false;
	_envelope.Clear();
	Stop();
	if (_status.state == SourceState::Stopped || _status.state == SourceState::Unavailable)
		_pipeline.Close();
}

std::string PlayerSource::SaveState() const
{
	return SettingsToJson(_settings);
}

std::expected<void, std::string> PlayerSource::LoadState(std::string_view json, StateUse)
{
	const std::expected<PlayerSettings, std::string> settings = SettingsFromJson<PlayerSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	SetSettings(*settings);
	return {};
}

std::string PlayerSource::ProposeBookmarkName() const
{
	return base::MegahertzText(CenterFrequency()) + " Baseband";
}

FrequencyRange PlayerSource::GetTunableRange() const
{
	return {CenterFrequency() - SampleRate() / 2, CenterFrequency() + SampleRate() / 2};
}

double PlayerSource::CenterFrequency() const
{
	// Our own recordings have one frequency. Others may change it on the way, but a source has only one.
	return _reader ? _reader->Metadata().captures[0].frequency : 0;
}

double PlayerSource::SampleRate() const
{
	return _reader ? _reader->Metadata().sampleRate / _settings.decimation : 0;
}

std::string PlayerSource::DescribeHardware(IqStreamKind stream) const
{
	std::string description = std::format("Copied from {}{}", base::ToUtf8(_settings.file.filename()),
		_settings.corrections.Describe(stream, _settings.decimation));
	if (_reader && !_reader->Metadata().description.empty())
		description += ": " + _reader->Metadata().description;
	return description;
}

double PlayerSource::Duration() const
{
	return _reader ? static_cast<double>(_reader->SampleCount()) / _reader->Metadata().sampleRate : 0;
}

uint64_t PlayerSource::PositionSample() const
{
	const Progress& progress = _progress.Get();
	return progress.jumpId == _control.jumpId ? progress.position : _control.jumpTarget;
}

double PlayerSource::Position() const
{
	if (!_reader)
		return 0;
	const bool isGoing = _status.state == SourceState::Running || _status.state == SourceState::Stopping;
	const uint64_t sample = isGoing ? PositionSample() : _stoppedPosition;
	return static_cast<double>(sample) / _reader->Metadata().sampleRate;
}

void PlayerSource::Seek(double seconds)
{
	if (!_reader)
		return;
	const double target = std::clamp(seconds, 0.0, Duration()) * _reader->Metadata().sampleRate;
	_stoppedPosition = std::min(static_cast<uint64_t>(target), _reader->SampleCount());
	++_control.jumpId;
	_control.jumpTarget = _stoppedPosition;
	SendControl();
}

void PlayerSource::SendControl()
{
	_controlToThread.Write(_control);
}

void PlayerSource::Play(std::stop_token stop, Progress progress)
{
	base::SetUpCurrentThread("player", base::ThreadPriority::Raised);
	using Clock = std::chrono::steady_clock;
	const double sampleRate = _reader->Metadata().sampleRate;
	const auto toDuration = [sampleRate](int samples)
	{
		return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(samples / sampleRate));
	};
	// Only for a wait that the stop request interrupts
	std::mutex mutex;
	std::condition_variable_any never;
	std::unique_lock lock(mutex);

	_progress.Write(progress);
	_sentSamples = 0;
	bool hasJumped = false; // since the last block
	dsp::RunEnd end = dsp::RunEnd::Stopped;
	Clock::time_point due = Clock::now();
	for (;;)
	{
		_controlToThread.Fetch();
		const Control& control = _controlToThread.Get();
		if (control.jumpId != progress.jumpId)
		{
			progress = {.jumpId = control.jumpId, .position = control.jumpTarget};
			hasJumped = true;
		}
		if (control.loop && progress.position >= _reader->SampleCount())
			progress.position = 0;

		const uint64_t blockPosition = progress.position;
		const base::Ref<dsp::Block> block = _pipeline.TryAcquire();
		int sampleCount = _blockSamples;
		if (block)
		{
			const std::optional<int> readCount = ReadBlock(*block, progress.position, control, hasJumped);
			progress.hasFailed = !readCount;
			sampleCount = readCount.value_or(0);
			if (sampleCount == 0)
				break;
			hasJumped = false;
		}
		else
		{
			// Somebody holds too many blocks. The signal goes on without them, as with a real receiver.
			progress.position += static_cast<uint64_t>(sampleCount);
			if (progress.position >= _reader->SampleCount())
				progress.position = control.loop ? progress.position % _reader->SampleCount() : _reader->SampleCount();
		}

		// A block is complete when its last sample has been received, as with a real receiver
		due += toDuration(sampleCount);
		const Clock::time_point now = Clock::now();
		if (now - due > kMaxLag)
			due = now;
		never.wait_until(lock, stop, due, [] { return false; });
		if (stop.stop_requested())
		{
			// This block doesn't get played any more, so the next start begins with it
			progress.position = blockPosition;
			end = _runEnd;
			break;
		}
		if (block)
			_pipeline.Publish(block);
		_sentSamples += static_cast<uint64_t>(sampleCount);
		_progress.Write(progress);
	}
	_progress.Write(progress);
	_pipeline.EndRun(end);
}

std::optional<int> PlayerSource::ReadBlock(
	dsp::Block& block, uint64_t& position, const Control& control, bool hasJumped)
{
	const io::SigMfMetadata& metadata = _reader->Metadata();
	const size_t sampleBytes = static_cast<size_t>(dsp::BytesPerSample(metadata.format));
	const dsp::BlockInfo info = DescribeBlock(position, hasJumped);
	block.Prepare(info, metadata.format, _blockSamples);
	const std::span<std::byte> bytes = block.WritableBytes();

	const uint64_t blockSamples = static_cast<uint64_t>(_blockSamples);
	uint64_t filled = 0;
	while (filled < blockSamples)
	{
		const uint64_t count = std::min(blockSamples - filled, _reader->SampleCount() - position);
		if (!_reader->Read(position, bytes.subspan(filled * sampleBytes, count * sampleBytes)))
			return std::nullopt;
		filled += count;
		position += count;
		if (position < _reader->SampleCount())
			continue;
		if (!control.loop)
			break;
		position = 0;
	}
	block.Prepare(info, metadata.format, static_cast<int>(filled));
	return static_cast<int>(filled);
}

dsp::BlockInfo PlayerSource::DescribeBlock(uint64_t position, bool hasJumped) const
{
	const io::SigMfMetadata& metadata = _reader->Metadata();
	dsp::BlockInfo info = {
		.firstSample = _sentSamples,
		.centerFrequency = metadata.captures[0].frequency,
		.jumped = hasJumped,
	};
	for (const io::SigMfCapture& capture : metadata.captures)
	{
		if (capture.firstSample > position)
			break;
		if (!capture.time)
			continue;
		const std::chrono::duration<double> sinceCapture(
			static_cast<double>(position - capture.firstSample) / metadata.sampleRate);
		info.time = *capture.time + std::chrono::duration_cast<std::chrono::system_clock::duration>(sinceCapture);
	}
	return info;
}

std::expected<void, std::string> PlayerProvider::CheckFile(const std::filesystem::path& file) const
{
	return io::BasebandReader::Open(file).transform([](const io::BasebandReader&) {});
}

std::unique_ptr<IIqSource> PlayerProvider::Create(ModuleContext&, std::string_view)
{
	return std::make_unique<PlayerSource>();
}

} // namespace modules
