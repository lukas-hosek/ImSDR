// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/FixedString.hpp"
#include "base/SpscQueue.hpp"
#include "base/TripleBuffer.hpp"
#include "dsp/StreamReader.hpp"
#include "io/RecordingFile.hpp"
#include "modules/IRecordable.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <semaphore>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace modules
{

// What the main thread knows when REC is pressed
struct RecordingTarget
{
	io::FileFormat format = io::FileFormat::SigMf;
	std::filesystem::path folderPattern; // "/iq/{year}-{month}", see io::ExpandFolder()
	std::string namePattern; // "{date} {time} {mode} {freq}", see io::ExpandFileName()
	std::vector<RecordingMacro> macros; // that can stand in both
	std::string description; // SigMF only: hardware settings and processing, as readable text
};

// What the processing thread knows when a file or a capture segment begins
struct RecordingStart
{
	dsp::SampleFormat format = dsp::SampleFormat::Ci16;
	double sampleRate = 0;
	int frameBytes = 0; // in a file of frames: how long each is. It counts as a sample then, and has no format.
	double centerFrequency = 0; // Hz, RF
	uint64_t skippedSamples = 0; // lost right before this segment
	std::chrono::system_clock::time_point time; // of the first sample, from its block; the default if it has none

	int BytesPerSample() const { return frameBytes > 0 ? frameBytes : dsp::BytesPerSample(format); }
};

// Writes the files of one module on a disk thread of its own, from a buffer that holds 4 s of samples
class RecordingWriter final
{
public:
	// A radio's first second of audio
	static constexpr size_t kPermanentAudioBytes = size_t{256} << 10;

	// Tests can open a file of their own. permanentBytes: this much of the buffer always exists, so that the first
	// samples of a file have room before the disk thread has made the rest.
	explicit RecordingWriter(std::string threadName, io::RecordingFileOpener openFile = io::CreateRecordingFile,
		size_t permanentBytes = kPermanentAudioBytes);
	~RecordingWriter(); // closes, and waits for the disk thread

	RecordingWriter(const RecordingWriter&) = delete;
	RecordingWriter& operator=(const RecordingWriter&) = delete;

	void SetTarget(const RecordingTarget& target); // for the next file

	// Processing thread. None of these wait, allocate or touch a file.
	void BeginFile(const RecordingStart& start); // ends the open file first
	// Two in a row with no samples between become one, after the gaps of both
	void BeginSegment(const RecordingStart& start);
	// False if the buffer is full or the file failed: then none of the samples are taken
	bool Write(std::span<const std::byte> samples);
	void EndFile();

	// Main thread
	// Fetches the status, which comes from the disk thread. runId: of the source, see dsp::BlockStream
	void Update(uint32_t runId = 0);
	const RecordingStatus& Status() const { return _status; } // requestId and Armed are the module's
	// With the losses of all files since this run of the source began
	dsp::QueueHealth Health() const { return _health; }
	// After the processing thread's last call: finishes the open file, then ends the thread
	void Close();
	bool IsClosed() const { return _isClosed; }

private:
	// Something that happens before the samples of a piece
	struct Mark
	{
		enum class Kind
		{
			None,
			FileBegins,
			SegmentBegins
		};

		Kind kind = Kind::None;
		RecordingStart start;
		uint32_t fileNumber = 0; // of the file that begins

		void Add(const Mark& later);
	};

	// A part of the buffer. The processing thread fills it, and the disk thread writes it.
	struct Piece
	{
		std::unique_ptr<std::byte[]> bytes;
		size_t capacity = 0; // a file with a low rate uses less of it, see RoomIn()
		size_t used = 0;
		Mark mark;
		bool endsFile = false;
		bool isPermanent = false;
	};

	// From the disk thread to the main thread
	struct DiskStatus
	{
		uint32_t fileNumber = 0; // of the file it began last
		bool isOpen = false;
		bool hasFailed = false;
		base::FixedString<256> fileName;
		base::FixedString<128> error;
		double sampleRate = 0;
		uint64_t bytes = 0; // in the file
		double seconds = 0;
		uint64_t bytesHandled = 0; // ever, also those that were thrown away after an error
		uint64_t bufferBytes = 0; // that the file can use of all pieces
	};

	static constexpr size_t kMaxPieces = 128;

	// How much goes into one piece of this file
	static size_t PieceBytes(const RecordingStart& start);

	// Processing thread
	void AddMark(const Mark& mark);
	bool Advance();
	Piece* TakeSpare();
	bool Reserve(size_t byteCount);
	size_t RoomIn(const Piece& piece) const { return std::min(piece.capacity, _pieceBytes) - piece.used; }
	void AddSpare(Piece* piece);
	void Send(Piece* piece);
	void ReturnSpares();
	void CountLoss(size_t byteCount);

	// Disk thread
	void RunDiskThread();
	void Handle(Piece& piece);
	void BeginDiskFile(const Mark& mark);
	void AllocatePieces(const RecordingStart& start);
	void MeasureBuffer();
	void BeginDiskSegment(const RecordingStart& start);
	void WriteToDisk(std::span<const std::byte> samples);
	// Between two pieces too, as a slow disk may not catch up for a long time
	void FlushAndReport();
	void EndDiskFile();
	void Fail(std::string_view error);
	void Recycle(Piece& piece);

	// Any thread
	void WakeDiskThread();

	const std::string _threadName;
	const io::RecordingFileOpener _openFile;

	// Processing thread only
	Piece* _current = nullptr; // null only before the first piece of a file
	std::array<Piece*, kMaxPieces> _spares = {};
	size_t _spareCount = 0;
	size_t _spareBytes = 0;
	Mark _pendingMark; // waits for the next piece, as the current one has samples from before it
	bool _isFileOpen = false;
	uint32_t _fileNumber = 0;
	int _bytesPerSample = 1;
	double _sampleRate = 1;
	size_t _pieceBytes = 0;
	double _currentGap = 0; // seconds

	// Between the processing thread and the disk thread. Each queue has room for every piece, so a push never fails.
	base::SpscQueue<Piece*> _toDisk{kMaxPieces};
	base::SpscQueue<Piece*> _toProcessing{kMaxPieces};
	std::atomic<uint32_t> _failedFileNumber = 0;
	std::atomic<bool> _isWakePending = false;
	std::counting_semaphore<> _wake{0};

	// From the processing thread to the main thread
	std::atomic<uint32_t> _openFileNumber = 0; // 0 while none is open
	std::atomic<uint64_t> _bytesAccepted = 0; // ever
	std::atomic<uint64_t> _lostSamples = 0; // in this file
	std::atomic<uint32_t> _lossesRunId = 0; // the run that the next three belong to
	std::atomic<uint32_t> _gaps = 0;
	std::atomic<double> _lostSeconds = 0;
	std::atomic<double> _longestGap = 0; // seconds

	// From the main thread to the processing thread
	std::atomic<uint32_t> _runId = 0;

	// From the main thread to the disk thread
	base::TripleBuffer<RecordingTarget> _target;
	std::atomic<bool> _isCloseRequested = false;

	// From the disk thread to the main thread
	base::TripleBuffer<DiskStatus> _diskStatus;
	std::atomic<bool> _isClosed = false;

	// Disk thread only
	std::vector<std::unique_ptr<Piece>> _pieces; // all that exist
	std::unique_ptr<io::IRecordingFile> _file; // null after an error
	bool _isFileActive = false; // from the piece that begins it to the one that ends it
	int _diskBytesPerSample = 1;
	size_t _diskPieceBytes = 0;
	uint64_t _bytesInFile = 0;
	uint64_t _skippedInFile = 0;
	std::chrono::steady_clock::time_point _lastFlush;
	DiskStatus _disk;

	// Main thread only
	RecordingStatus _status;
	dsp::QueueHealth _health;

	std::jthread _thread; // last, so that everything it uses exists before and after it
};

} // namespace modules
