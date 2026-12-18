// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/RecordingFile.hpp"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace test
{

// A disk that a test can hold up, and that keeps what is written to it
struct FakeRecordingDisk
{
	std::mutex mutex;
	std::vector<std::byte> bytes;
	std::vector<io::SigMfCapture> captures;
	io::RecordingFileSpec spec;
	std::string writeError; // for the next write
	int finishCount = 0;
	std::atomic<int> openCount = 0;
	std::atomic<int> flushCount = 0;
	std::atomic<bool> isHeld = false;
	std::atomic<bool> isOpeningHeld = false; // after it has been counted
	std::atomic<std::chrono::milliseconds> writeTime = {}; // of each write
};

inline FakeRecordingDisk* gFakeRecordingDisk = nullptr;

class FakeRecordingFile final : public io::IRecordingFile
{
public:
	const std::filesystem::path& Path() const override { return _path; }

	std::expected<void, std::string> BeginSegment(const io::SigMfCapture& capture) override
	{
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		gFakeRecordingDisk->captures.push_back(capture);
		return {};
	}

	std::expected<void, std::string> Write(std::span<const std::byte> samples) override
	{
		while (gFakeRecordingDisk->isHeld)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		std::this_thread::sleep_for(gFakeRecordingDisk->writeTime.load());
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		if (!gFakeRecordingDisk->writeError.empty())
			return std::unexpected(std::exchange(gFakeRecordingDisk->writeError, ""));
		gFakeRecordingDisk->bytes.insert(gFakeRecordingDisk->bytes.end(), samples.begin(), samples.end());
		return {};
	}

	std::expected<void, std::string> Flush() override
	{
		++gFakeRecordingDisk->flushCount;
		return {};
	}

	std::expected<void, std::string> Finish() override
	{
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		++gFakeRecordingDisk->finishCount;
		return {};
	}

private:
	std::filesystem::path _path = "fake.sigmf-data";
};

inline std::expected<std::unique_ptr<io::IRecordingFile>, std::string> OpenFakeRecordingFile(
	const io::RecordingFileSpec& spec, const io::SigMfCapture& first)
{
	{
		const std::scoped_lock lock(gFakeRecordingDisk->mutex);
		gFakeRecordingDisk->spec = spec;
		gFakeRecordingDisk->captures.assign(1, first);
	}
	++gFakeRecordingDisk->openCount;
	while (gFakeRecordingDisk->isOpeningHeld)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	return std::make_unique<FakeRecordingFile>();
}

// Installs the fake disk for one test
class FakeRecordingDiskScope final
{
public:
	FakeRecordingDiskScope() { gFakeRecordingDisk = &_disk; }
	~FakeRecordingDiskScope() { gFakeRecordingDisk = nullptr; }

	FakeRecordingDisk* operator->() { return &_disk; }

private:
	FakeRecordingDisk _disk;
};

} // namespace test
