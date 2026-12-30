// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
// Records with ImSDR's own classes, for tests/test_recording.py.
//
// A known signal with a RecordingWriter, for the tests that kill it, fill its disk or need a large file:
// imsdr_record_tool record folder=<path> format=sigmf|wav|cadu rate=<Hz> seconds=<n> fast=0|1 segment=<samples>
// Sample g of the signal, counting the skipped ones, holds g: I = g & 0xFFFF and Q = g >> 16, as 16-bit numbers. In
// CADU, 256 of them make a frame.
// In real time, unless fast=1: then as fast as the disk takes it. With segment=N, 1000 samples are skipped after
// every N, and a capture segment begins. Prints "file <name>" once the file is open, and at the end
// "end <state> <bytes> <lost samples> <error>".
//
// What the player plays, with the baseband recorder:
// imsdr_record_tool copy file=<recording> folder=<path> format=native|ci16|cf32 decimation=<n>
//     slice=<Hz, its width, or 0 for the whole span> center=<Hz, of the slice>
#include "base/Paths.hpp"
#include "modules/RecordingWriter.hpp"
#include "modules/recorder/BasebandRecorder.hpp"
#include "modules/sources/player/PlayerSource.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"
#include "tools/Tool.hpp"

#include <cstdio>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

constexpr int64_t kRecordToolBlock = 4096;
constexpr int64_t kRecordToolSkip = 1000;
constexpr int kRecordToolFrameSamples = 256;

static std::string_view NameOfRecordingState(modules::RecordingStatus::State state)
{
	using State = modules::RecordingStatus::State;
	switch (state)
	{
	case State::Off:
		return "Off";
	case State::Armed:
		return "Armed";
	case State::Recording:
		return "Recording";
	case State::Finishing:
		return "Finishing";
	case State::Failed:
		return "Failed";
	}
	return "";
}

static io::FileFormat FileFormatNamed(std::string_view name)
{
	using enum io::FileFormat;
	for (const auto& [format, formatName] : {std::pair{SigMf, "sigmf"}, {Wav, "wav"}, {Cadu, "cadu"}})
		if (name == formatName)
			return format;
	throw std::runtime_error("no such format: " + std::string(name));
}

static void Record(const tools::Arguments& arguments)
{
	const io::FileFormat format = FileFormatNamed(arguments.Text("format"));
	const double sampleRate = arguments.Number("rate");
	const auto sampleCount = static_cast<int64_t>(arguments.Number("seconds") * sampleRate);
	const bool isFast = arguments.Integer("fast") != 0;
	const auto segmentLength = static_cast<int64_t>(arguments.Number("segment"));

	modules::RecordingWriter writer("Disk");
	writer.SetTarget({
		.format = format,
		.folder = base::PathFromUtf8(arguments.Text("folder")),
		.namePattern = "record",
		.label = "Record tool",
	});
	const auto startTime = std::chrono::system_clock::now();
	const auto startOfLoop = std::chrono::steady_clock::now();
	modules::RecordingStart start = {.sampleRate = sampleRate, .centerFrequency = 100e6, .time = startTime};
	if (format == io::FileFormat::Cadu)
	{
		start.sampleRate = sampleRate / kRecordToolFrameSamples;
		start.frameBytes = kRecordToolFrameSamples * dsp::BytesPerSample(start.format);
	}
	writer.BeginFile(start);

	std::vector<int16_t> block;
	bool isFileNameShown = false;
	int64_t globalIndex = 0;
	for (int64_t written = 0; written < sampleCount;)
	{
		int64_t length = std::min(kRecordToolBlock, sampleCount - written);
		if (segmentLength > 0)
			length = std::min(length, segmentLength - written % segmentLength);
		block.clear();
		for (int64_t g = globalIndex; g < globalIndex + length; ++g)
		{
			block.push_back(static_cast<int16_t>(g & 0xFFFF));
			block.push_back(static_cast<int16_t>((g >> 16) & 0xFFFF));
		}
		const auto bytes = std::as_bytes(std::span(block));
		while (!writer.Write(bytes))
		{
			writer.Update();
			if (writer.Status().state == modules::RecordingStatus::State::Failed)
				break;
			std::this_thread::sleep_for(1ms);
		}
		writer.Update();
		if (writer.Status().state == modules::RecordingStatus::State::Failed)
			break;
		if (!isFileNameShown && !writer.Status().fileName.IsEmpty())
		{
			std::printf("file %s\n", writer.Status().fileName.CString());
			std::fflush(stdout);
			isFileNameShown = true;
		}

		written += length;
		globalIndex += length;
		if (segmentLength > 0 && written % segmentLength == 0 && written < sampleCount)
		{
			globalIndex += kRecordToolSkip;
			start.skippedSamples = kRecordToolSkip;
			start.time = startTime + std::chrono::duration_cast<std::chrono::system_clock::duration>(
				std::chrono::duration<double>(double(globalIndex) / sampleRate));
			writer.BeginSegment(start);
		}
		if (!isFast)
			std::this_thread::sleep_until(startOfLoop + std::chrono::duration<double>(double(written) / sampleRate));
	}

	writer.EndFile();
	writer.Close();
	while (!writer.IsClosed())
		std::this_thread::sleep_for(1ms);
	writer.Update();
	const modules::RecordingStatus& status = writer.Status();
	std::printf("end %.*s %llu %llu %s\n", static_cast<int>(NameOfRecordingState(status.state).size()),
		NameOfRecordingState(status.state).data(), static_cast<unsigned long long>(status.bytes),
		static_cast<unsigned long long>(status.lostSamples), status.error.CString());
}

static modules::BasebandFormat BasebandFormatNamed(std::string_view name)
{
	using enum modules::BasebandFormat;
	for (const auto& [format, formatName] : {std::pair{Native, "native"}, {Ci16, "ci16"}, {Cf32, "cf32"}})
		if (name == formatName)
			return format;
	throw std::runtime_error("no such format: " + std::string(name));
}

static void Copy(const tools::Arguments& arguments)
{
	using modules::SourceState;
	modules::PlayerSource player;
	player.SetSettings({
		.file = base::PathFromUtf8(arguments.Text("file")),
		.decimation = arguments.Integer("decimation"),
		.loop = false,
	});
	const auto hasState = [&player](SourceState state)
	{
		return test::UpdateUntil(player, [&player, state] { return player.GetStatus().state == state; });
	};
	if (!hasState(SourceState::Stopped))
		throw std::runtime_error("can't open the file");

	test::TestContext app;
	modules::BasebandRecorder recorder(app.context);
	const int sliceWidth = arguments.Integer("slice");
	recorder.SetSettings({
		.capture = sliceWidth > 0 ? modules::BasebandCapture::Slice : modules::BasebandCapture::Full,
		.sliceWidth = sliceWidth,
		.format = BasebandFormatNamed(arguments.Text("format")),
		.recordingFolder = base::PathFromUtf8(arguments.Text("folder")),
		.recordingName = "copy",
	});
	recorder.SetCenter(arguments.Number("center"), {});
	recorder.SetInput(&player);
	// Armed, so that it gets the first sample
	recorder.SetRecording(true);
	player.Start();
	if (!hasState(SourceState::Stopped))
		throw std::runtime_error("the file doesn't end");
	recorder.Close();
	player.Close();
	if (!test::UpdateUntil(recorder, [&recorder] { return recorder.IsClosed(); }) ||
		!test::UpdateUntil(player, [&player] { return player.IsClosed(); }))
		throw std::runtime_error("the recording isn't finished");
	if (recorder.Health().gaps > 0)
		throw std::runtime_error("samples were lost");
}

static const tools::Routines kRecordToolRoutines = {{"copy", Copy}, {"record", Record}};

int main(int argc, char** argv)
{
	return tools::RunRoutine(kRecordToolRoutines, std::span(argv, argv + argc));
}
