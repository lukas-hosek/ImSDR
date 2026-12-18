// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/RecordingWriter.hpp"

#include "base/Paths.hpp"
#include "base/Thread.hpp"
#include "io/RecordingName.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <utility>

namespace modules
{

using namespace std::chrono_literals;

constexpr double kBufferSeconds = 4;
constexpr size_t kPermanentPieces = 4;
constexpr size_t kSmallestPieceBytes = size_t{64} << 10;
constexpr size_t kLargestPieceBytes = size_t{8} << 20;
// Small pieces reach the disk sooner, large ones need fewer calls
constexpr double kPiecesPerSecond = 16;
// Also how much a crash can lose
constexpr auto kFlushInterval = 1s;

void RecordingWriter::Mark::Add(const Mark& later)
{
	if (kind == Kind::None)
	{
		*this = later;
		return;
	}
	// Nothing was written between the two: the samples begin with the later one, after the gaps of both
	const uint64_t skippedSamples = start.skippedSamples + later.start.skippedSamples;
	start = later.start;
	start.skippedSamples = skippedSamples;
	if (later.kind == Kind::FileBegins)
	{
		kind = later.kind;
		fileNumber = later.fileNumber;
	}
}

RecordingWriter::RecordingWriter(std::string threadName, io::RecordingFileOpener openFile, size_t permanentBytes)
	: _threadName(std::move(threadName)), _openFile(openFile)
{
	for (size_t i = 0; i < kPermanentPieces; ++i)
	{
		auto piece = std::make_unique<Piece>();
		piece->capacity = permanentBytes / kPermanentPieces;
		piece->bytes = std::make_unique<std::byte[]>(piece->capacity);
		piece->isPermanent = true;
		static_cast<void>(_toProcessing.TryPush(piece.get()));
		_pieces.push_back(std::move(piece));
	}
	_thread = std::jthread([this] { RunDiskThread(); });
}

RecordingWriter::~RecordingWriter()
{
	if (!_isCloseRequested)
		Close();
}

size_t RecordingWriter::PieceBytes(const RecordingStart& start)
{
	const double bytesPerSecond = start.sampleRate * dsp::BytesPerSample(start.format);
	const size_t pieceBytes =
		size_t(std::ceil(bytesPerSecond / kPiecesPerSecond / kSmallestPieceBytes)) * kSmallestPieceBytes;
	return std::clamp(pieceBytes, kSmallestPieceBytes, kLargestPieceBytes);
}

void RecordingWriter::SetTarget(const RecordingTarget& target)
{
	_target.Write(target);
}

void RecordingWriter::BeginFile(const RecordingStart& start)
{
	EndFile();
	_isFileOpen = true;
	++_fileNumber;
	_bytesPerSample = dsp::BytesPerSample(start.format);
	_sampleRate = start.sampleRate;
	_pieceBytes = PieceBytes(start);
	_spareBytes = 0;
	for (const Piece* const piece : std::span(_spares.data(), _spareCount))
		_spareBytes += RoomIn(*piece);
	_currentGap = 0;
	_lostSamples.store(0, std::memory_order_relaxed);
	_openFileNumber.store(_fileNumber);
	AddMark({.kind = Mark::Kind::FileBegins, .start = start, .fileNumber = _fileNumber});
}

void RecordingWriter::BeginSegment(const RecordingStart& start)
{
	if (_isFileOpen)
		AddMark({.kind = Mark::Kind::SegmentBegins, .start = start});
}

void RecordingWriter::AddMark(const Mark& mark)
{
	if (_current && _current->used == 0)
		_current->mark.Add(mark);
	else
		_pendingMark.Add(mark);
	// The samples before it go first. Then the disk thread should hear of it at once, before the samples after it.
	if (!_current || _current->used > 0)
		Advance();
	if (_current && _current->used == 0 && _current->mark.kind != Mark::Kind::None)
		Advance();
}

bool RecordingWriter::Write(std::span<const std::byte> samples)
{
	if (!_isFileOpen || _failedFileNumber.load(std::memory_order_relaxed) == _fileNumber)
		return false;
	if (!Reserve(samples.size()))
	{
		CountLoss(samples.size());
		return false;
	}
	_currentGap = 0;
	// Before a piece with them can reach the disk thread, which counts them as handled
	_bytesAccepted.store(_bytesAccepted.load(std::memory_order_relaxed) + samples.size(), std::memory_order_relaxed);

	while (!samples.empty())
	{
		// Can't fail, as Reserve() has made sure
		if (!_current || RoomIn(*_current) == 0 || _pendingMark.kind != Mark::Kind::None)
			Advance();
		const size_t count = std::min(samples.size(), RoomIn(*_current));
		std::memcpy(_current->bytes.get() + _current->used, samples.data(), count);
		_current->used += count;
		samples = samples.subspan(count);
	}
	// A full piece goes at once, so that the disk thread is never later than it has to be
	if (_current && RoomIn(*_current) == 0)
		Advance();
	return true;
}

void RecordingWriter::EndFile()
{
	if (!_isFileOpen)
		return;
	_isFileOpen = false;
	_openFileNumber.store(0);
	// Nothing follows it. If it was the beginning of the file, the disk thread never heard of the file.
	_pendingMark = {};
	if (_current)
	{
		_current->endsFile = true;
		Send(std::exchange(_current, nullptr));
	}
	ReturnSpares();
}

// Sends the current piece to the disk thread and makes the next one current. If there is no next one, the current
// one stays.
bool RecordingWriter::Advance()
{
	Piece* const next = TakeSpare();
	if (!next)
		return false;
	if (_current)
		Send(_current);
	_current = next;
	_current->mark = std::exchange(_pendingMark, {});
	return true;
}

RecordingWriter::Piece* RecordingWriter::TakeSpare()
{
	if (_spareCount > 0)
	{
		Piece* const piece = _spares[--_spareCount];
		_spareBytes -= RoomIn(*piece);
		return piece;
	}
	return _toProcessing.TryPop().value_or(nullptr);
}

// Makes sure that the current piece and the spares have room for so many bytes
bool RecordingWriter::Reserve(size_t byteCount)
{
	const bool canUseCurrent = _current && _pendingMark.kind == Mark::Kind::None;
	const size_t roomInCurrent = canUseCurrent ? RoomIn(*_current) : 0;
	while (roomInCurrent + _spareBytes < byteCount)
	{
		const std::optional<Piece*> piece = _toProcessing.TryPop();
		if (!piece)
			return false;
		AddSpare(*piece);
	}
	return true;
}

void RecordingWriter::AddSpare(Piece* piece)
{
	_spares[_spareCount++] = piece;
	_spareBytes += RoomIn(*piece);
}

void RecordingWriter::Send(Piece* piece)
{
	static_cast<void>(_toDisk.TryPush(std::move(piece)));
	WakeDiskThread();
}

// So that the disk thread can free the pieces it made for this file. The permanent ones stay here.
void RecordingWriter::ReturnSpares()
{
	// Only those that are there now: the disk thread may send more back meanwhile, which it then frees itself
	for (size_t count = _toProcessing.Size(); count > 0; --count)
	{
		const std::optional<Piece*> piece = _toProcessing.TryPop();
		if (!piece)
			break;
		AddSpare(*piece);
	}
	size_t keptCount = 0;
	for (Piece* const piece : std::span(_spares.data(), _spareCount))
	{
		if (piece->isPermanent)
			_spares[keptCount++] = piece;
		else
		{
			_spareBytes -= RoomIn(*piece);
			Send(piece);
		}
	}
	_spareCount = keptCount;
}

void RecordingWriter::CountLoss(size_t byteCount)
{
	const uint64_t samples = byteCount / static_cast<size_t>(_bytesPerSample);
	_lostSamples.store(_lostSamples.load(std::memory_order_relaxed) + samples, std::memory_order_relaxed);

	const uint32_t runId = _runId.load(std::memory_order_relaxed);
	if (_lossesRunId.load(std::memory_order_relaxed) != runId)
	{
		_currentGap = 0;
		_gaps.store(0, std::memory_order_relaxed);
		_lostSeconds.store(0, std::memory_order_relaxed);
		_longestGap.store(0, std::memory_order_relaxed);
		_lossesRunId.store(runId, std::memory_order_release);
	}
	if (_currentGap == 0)
		_gaps.store(_gaps.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
	const double seconds = static_cast<double>(samples) / _sampleRate;
	_currentGap += seconds;
	_lostSeconds.store(_lostSeconds.load(std::memory_order_relaxed) + seconds, std::memory_order_relaxed);
	_longestGap.store(std::max(_longestGap.load(std::memory_order_relaxed), _currentGap), std::memory_order_relaxed);
}

void RecordingWriter::WakeDiskThread()
{
	if (!_isWakePending.exchange(true))
		_wake.release();
}

void RecordingWriter::Update(uint32_t runId)
{
	_runId.store(runId, std::memory_order_relaxed);
	_diskStatus.Fetch();
	const DiskStatus& disk = _diskStatus.Get();
	// After the disk thread's status, so that it can't count more than was accepted
	const uint64_t accepted = _bytesAccepted.load(std::memory_order_relaxed);
	const uint32_t openFileNumber = _openFileNumber.load();
	const bool isDiskAtThisFile = openFileNumber == 0 || disk.fileNumber == openFileNumber;

	using State = RecordingStatus::State;
	if (openFileNumber != 0)
		_status.state = isDiskAtThisFile && disk.hasFailed ? State::Failed : State::Recording;
	else if (disk.isOpen || accepted > disk.bytesHandled)
		_status.state = State::Finishing;
	else
		_status.state = disk.hasFailed ? State::Failed : State::Off;
	_status.bytesWaiting = accepted - std::min(accepted, disk.bytesHandled);
	_status.lostSamples = _lostSamples.load(std::memory_order_relaxed);
	// Until the disk thread has begun the new file, the last one's name and size would be wrong
	_status.fileName = isDiskAtThisFile ? disk.fileName : "";
	_status.error = isDiskAtThisFile ? disk.error : "";
	_status.bytes = isDiskAtThisFile ? disk.bytes : 0;
	_status.seconds = isDiskAtThisFile ? disk.seconds : 0;

	_health = {
		.fill = disk.bufferBytes == 0 ? 0 : std::min(1.0f, float(_status.bytesWaiting) / float(disk.bufferBytes)),
	};
	if (_lossesRunId.load(std::memory_order_acquire) == runId)
	{
		_health.gaps = _gaps.load(std::memory_order_relaxed);
		_health.lostSeconds = _lostSeconds.load(std::memory_order_relaxed);
		_health.longestGap = _longestGap.load(std::memory_order_relaxed);
	}
}

void RecordingWriter::Close()
{
	// The processing thread has made its last call, so this one may end its file
	EndFile();
	_isCloseRequested = true;
	WakeDiskThread();
}

void RecordingWriter::RunDiskThread()
{
	base::SetUpCurrentThread(_threadName, base::ThreadPriority::Normal);
	for (;;)
	{
		// Read before the queue is emptied: everything sent before Close() is then written
		const bool isClosing = _isCloseRequested;
		// Before the queue is emptied: a piece sent after that wakes the thread again
		_isWakePending = false;
		while (const std::optional<Piece*> piece = _toDisk.TryPop())
		{
			Handle(**piece);
			FlushAndReport();
		}
		FlushAndReport();
		if (isClosing)
			break;
		static_cast<void>(_wake.try_acquire_for(kFlushInterval));
	}
	if (_isFileActive)
		EndDiskFile();
	_diskStatus.Write(_disk);
	_isClosed = true;
}

void RecordingWriter::Handle(Piece& piece)
{
	if (piece.mark.kind == Mark::Kind::FileBegins)
		BeginDiskFile(piece.mark);
	else if (piece.mark.kind == Mark::Kind::SegmentBegins)
		BeginDiskSegment(piece.mark.start);
	if (piece.used > 0)
		WriteToDisk({piece.bytes.get(), piece.used});
	_disk.bytesHandled += piece.used;
	if (piece.endsFile)
		EndDiskFile();
	Recycle(piece);
}

// None for the samples of a played file that doesn't say when it was recorded
static std::optional<std::chrono::system_clock::time_point> RecordedTime(const RecordingStart& start)
{
	if (start.time == std::chrono::system_clock::time_point())
		return std::nullopt;
	return start.time;
}

void RecordingWriter::BeginDiskFile(const Mark& mark)
{
	if (_isFileActive)
		EndDiskFile();
	const RecordingStart& start = mark.start;
	_isFileActive = true;
	_diskBytesPerSample = dsp::BytesPerSample(start.format);
	_bytesInFile = 0;
	_skippedInFile = 0;
	_disk.fileNumber = mark.fileNumber;
	_disk.isOpen = true;
	_disk.hasFailed = false;
	_disk.fileName = "";
	_disk.error = "";
	_disk.sampleRate = start.sampleRate;
	_disk.bytes = 0;
	_disk.seconds = 0;
	// First, as the permanent pieces last only a moment at a high rate
	AllocatePieces(start);
	// On some disks, opening a file takes seconds
	_diskStatus.Write(_disk);

	_target.Fetch();
	const RecordingTarget& target = _target.Get();
	const std::chrono::time_zone* zone = nullptr;
	try
	{
		zone = std::chrono::current_zone();
	}
	catch (const std::runtime_error&)
	{
		// The system has no time zones: the name then has UTC
	}
	const io::RecordingNameFields nameFields = {
		.label = target.label,
		.centerFrequency = start.centerFrequency,
		.sampleRate = start.sampleRate,
		.time = RecordedTime(start).value_or(std::chrono::system_clock::now()),
	};
	auto file = _openFile(
		{
			.format = target.format,
			.folder = target.folder,
			.name = io::ExpandRecordingName(target.namePattern, nameFields, zone),
			.sampleFormat = start.format,
			.sampleRate = start.sampleRate,
			.description = target.description,
		},
		{.frequency = start.centerFrequency, .time = RecordedTime(start), .globalIndex = 0});
	if (!file)
	{
		Fail(file.error());
		return;
	}
	_file = std::move(*file);
	_disk.fileName = std::string_view(base::ToUtf8(_file->Path().filename()));
	_lastFlush = std::chrono::steady_clock::now();
}

void RecordingWriter::AllocatePieces(const RecordingStart& start)
{
	_diskPieceBytes = PieceBytes(start);
	const double bytesPerSecond = start.sampleRate * _diskBytesPerSample;
	// Enough for cf32 at 20 MS/s, the most that a source delivers
	static_assert(double((kMaxPieces - kPermanentPieces) * kLargestPieceBytes) >= kBufferSeconds * 160e6);
	const size_t wanted = size_t(std::ceil(kBufferSeconds * bytesPerSecond / double(_diskPieceBytes)));
	// Some of the last file may still be on their way back, and may be too small for this one
	const ptrdiff_t existing = std::ranges::count_if(_pieces, [this](const std::unique_ptr<Piece>& piece)
	{
		return !piece->isPermanent && piece->capacity >= _diskPieceBytes;
	});
	for (size_t count = size_t(existing); count < wanted && _pieces.size() < kMaxPieces; ++count)
	{
		auto piece = std::make_unique<Piece>();
		// Filled with zeros here, so that the processing thread never waits for the system to provide the memory
		piece->bytes = std::make_unique<std::byte[]>(_diskPieceBytes);
		piece->capacity = _diskPieceBytes;
		// The processing thread may have ended the file already. Then it returns no more pieces before the end of the
		// next file, and they would take the memory until then.
		if (_openFileNumber.load() != _disk.fileNumber)
			break;
		static_cast<void>(_toProcessing.TryPush(piece.get()));
		_pieces.push_back(std::move(piece));
	}
	MeasureBuffer();
}

void RecordingWriter::MeasureBuffer()
{
	_disk.bufferBytes = 0;
	for (const std::unique_ptr<Piece>& piece : _pieces)
		_disk.bufferBytes += std::min(piece->capacity, _diskPieceBytes);
}

void RecordingWriter::BeginDiskSegment(const RecordingStart& start)
{
	if (!_file)
		return;
	_skippedInFile += start.skippedSamples;
	const uint64_t samplesInFile = _bytesInFile / uint64_t(_diskBytesPerSample);
	const auto result = _file->BeginSegment({
		.firstSample = samplesInFile,
		.frequency = start.centerFrequency,
		.time = RecordedTime(start),
		.globalIndex = samplesInFile + _skippedInFile,
	});
	if (!result)
		Fail(result.error());
}

void RecordingWriter::WriteToDisk(std::span<const std::byte> samples)
{
	if (!_file)
		return;
	if (const auto result = _file->Write(samples); !result)
	{
		Fail(result.error());
		return;
	}
	_bytesInFile += samples.size();
	_disk.bytes = _bytesInFile;
	_disk.seconds = double(_bytesInFile / uint64_t(_diskBytesPerSample)) / std::max(_disk.sampleRate, 1.0);
}

void RecordingWriter::FlushAndReport()
{
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if (_file && now - _lastFlush >= kFlushInterval)
	{
		_lastFlush = now;
		if (const auto result = _file->Flush(); !result)
			Fail(result.error());
	}
	_diskStatus.Write(_disk);
}

void RecordingWriter::EndDiskFile()
{
	_isFileActive = false;
	_disk.isOpen = false;
	if (!_file)
		return;
	const auto result = _file->Finish();
	_file.reset();
	if (!result)
		Fail(result.error());
}

// The file is finished as far as it got, and the rest of its samples are thrown away
void RecordingWriter::Fail(std::string_view error)
{
	_disk.hasFailed = true;
	_disk.error = base::FixedString<128>::Format("{}, stopped", error);
	_failedFileNumber.store(_disk.fileNumber, std::memory_order_relaxed);
	if (_file)
		static_cast<void>(_file->Finish());
	_file.reset();
	_disk.isOpen = false;
	// At once, as the module ends the recording when it sees this
	_diskStatus.Write(_disk);
}

void RecordingWriter::Recycle(Piece& piece)
{
	piece.used = 0;
	piece.mark = {};
	piece.endsFile = false;
	// Once the processing thread has ended its file, the pieces made for it are freed as they come back. Those that it
	// returns arrive after the end of the file, so the next file, which may need other sizes, can't keep them.
	if (piece.isPermanent || _openFileNumber.load() == _disk.fileNumber)
	{
		static_cast<void>(_toProcessing.TryPush(&piece));
		return;
	}
	std::erase_if(_pieces, [&piece](const std::unique_ptr<Piece>& owned) { return owned.get() == &piece; });
	MeasureBuffer();
}

} // namespace modules
