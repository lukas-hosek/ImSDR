// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/RecordingSwitch.hpp"

#include <utility>

namespace modules
{

RecordingSwitch::RecordingSwitch(std::string threadName, io::RecordingFileOpener openFile, size_t permanentBytes)
	: _writer(std::move(threadName), openFile, permanentBytes)
{
}

bool RecordingSwitch::Set(bool on, const RecordingTarget& target)
{
	if (on == _request.on || _isClosing)
		return false;
	if (on)
	{
		_writer.SetTarget(target);
		_request = {.id = _request.id + 1, .on = true};
	}
	else
		_request.on = false;
	return true;
}

bool RecordingSwitch::IsArmed() const
{
	return _request.on && _progress.requestId != _request.id;
}

void RecordingSwitch::PressAgain()
{
	if (IsArmed())
		++_request.id;
}

bool RecordingSwitch::Update(const RecordingProgress& progress, uint32_t runId, bool isProcessorClosed)
{
	_progress = progress;
	_writer.Update(runId);
	if (_isClosing && isProcessorClosed && !_writer.IsClosed())
		_writer.Close();

	// Only the recording of this press can release it. An older one that ended or failed says nothing about it.
	const bool isFileOfThisPress = _progress.requestId == _request.id;
	const bool hasEnded = _progress.isOver || _writer.Status().state == RecordingStatus::State::Failed;
	if (!_request.on || !isFileOfThisPress || !hasEnded)
		return false;
	_request.on = false;
	return true;
}

RecordingStatus RecordingSwitch::Status() const
{
	using State = RecordingStatus::State;
	RecordingStatus status;
	// Until its file begins, the writer's state belongs to an earlier press. That one only matters if it is still being
	// finished, and nothing follows it.
	const bool isFinishingEarlier = !_request.on && _writer.Status().state == State::Finishing;
	if (_progress.requestId == _request.id || isFinishingEarlier || _isClosing)
		status = _writer.Status();
	else if (_request.on)
		status.state = State::Armed;
	status.requestId = _request.id;
	return status;
}

void RecordingSwitch::Close()
{
	// Not if its file is open: the blocks that are still queued belong to it
	if (IsArmed())
		_request.on = false;
	_isClosing = true;
}

void RecordingFollower::Follow(const RecordingRequest& request)
{
	if (request.on && request.id != _requestId)
	{
		EndFile(); // of the press before, if the release in between was skipped
		_requestId = request.id;
		_isWanted = true;
	}
	else if (!request.on && _isWanted)
	{
		EndFile();
		_isWanted = false;
	}
}

void RecordingFollower::Begin(const RecordingStart& start)
{
	_writer.BeginFile(start);
	_isFileOpen = true;
	_progress = {.requestId = _requestId, .isOver = false};
}

void RecordingFollower::EndRun()
{
	if (!_isFileOpen)
		return;
	EndFile();
	_isWanted = false;
	_progress.isOver = true;
}

void RecordingFollower::EndFile()
{
	if (!_isFileOpen)
		return;
	_writer.EndFile();
	_isFileOpen = false;
}

} // namespace modules
