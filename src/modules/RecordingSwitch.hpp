// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"
#include "modules/RecordingWriter.hpp"

#include <cstdint>
#include <string>

namespace modules
{

// What the processing thread says of its recording. Kept while no run is going.
struct RecordingProgress
{
	uint32_t requestId = 0; // the press of REC whose file began last
	bool isOver = false; // that recording ended by itself, as the run stopped
};

// The main thread's half of a REC key: its presses, the writer, and the status for the UI. The processor follows the
// presses with a RecordingFollower.
class RecordingSwitch final
{
public:
	// As for the writer
	RecordingSwitch(std::string threadName, io::RecordingFileOpener openFile,
		size_t permanentBytes = RecordingWriter::kPermanentAudioBytes);

	RecordingWriter& Writer() { return _writer; } // for the processor
	const RecordingRequest& Request() const { return _request; } // to send to the processor

	// A press or a release. True if the processor has to hear of it.
	[[nodiscard]] bool Set(bool on, const RecordingTarget& target);
	// Its file hasn't begun yet, so its folder, name and description can still change: see SetTarget()
	bool IsArmed() const;
	void SetTarget(const RecordingTarget& target) { _writer.SetTarget(target); }
	// Counts as a new press if it is armed: the processor uses each one once, and may have seen this one already
	void PressAgain();

	// Once per frame, with the processor's latest word. True if REC was released, because the recording ended by
	// itself. runId: of the source, for the writer's health. isProcessorClosed: the processing thread has ended, and so
	// has its use of the writer.
	[[nodiscard]] bool Update(const RecordingProgress& progress, uint32_t runId, bool isProcessorClosed);
	RecordingStatus Status() const;
	dsp::QueueHealth Health() const { return _writer.Health(); }

	// Finishes the file once the processor is closed too, see Update(). REC is released if it has no file, and can't be
	// pressed again.
	void Close();
	bool IsClosing() const { return _isClosing; }
	bool IsClosed() const { return _writer.IsClosed(); }

private:
	RecordingRequest _request;
	RecordingProgress _progress;
	bool _isClosing = false;
	RecordingWriter _writer;
};

// The processing thread's half of a REC key
class RecordingFollower final
{
public:
	explicit RecordingFollower(RecordingWriter& writer) : _writer(writer) {}

	// With every new control. Each press is used once, so that a recording which ended by itself never starts again.
	void Follow(const RecordingRequest& request);
	bool ShouldBegin() const { return _isWanted && !_isFileOpen; }
	void Begin(const RecordingStart& start);
	bool IsFileOpen() const { return _isFileOpen; }
	// The run is over, and so is the recording: REC has to be released
	void EndRun();

	const RecordingProgress& Progress() const { return _progress; }

private:
	void EndFile();

	RecordingWriter& _writer;
	uint32_t _requestId = 0; // the last press
	bool _isWanted = false; // REC is on: a file begins with the next block
	bool _isFileOpen = false;
	RecordingProgress _progress;
};

} // namespace modules
