// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Block.hpp"

#include <atomic>
#include <filesystem>
#include <span>
#include <stop_token>
#include <thread>
#include <vector>

namespace modules
{

// The level along a recording, for the transport bar. It is measured in the background from short pieces spread over
// the file, so that even a file of many gigabytes takes only moments.
class FileEnvelope final
{
public:
	static constexpr int kPointCount = 1000;
	// The level of a point is the power of its piece. The total power of a band changes by a few dB at most, so the
	// scale reaches from a little below the quietest piece to a little above the loudest. A steady file gets a flat
	// line in the middle, not a magnified noise.
	static constexpr float kMarginDb = 3;
	static constexpr float kMinRangeDb = 12;

	// Forgets the last file, unless it is this one in this format. The format may differ from what the file says.
	void Measure(const std::filesystem::path& file, dsp::SampleFormat format);
	void Clear();
	// From 0 to 1 at evenly spaced points over the whole file. Empty until all are known, and if the file can't be
	// read.
	std::span<const float> Levels() const;

private:
	void Run(std::stop_token stop, const std::filesystem::path& file, dsp::SampleFormat format);

	std::filesystem::path _file; // empty: none
	dsp::SampleFormat _format = dsp::SampleFormat::Cf32;
	std::vector<float> _levels; // only the thread writes them, until _isDone
	std::atomic<bool> _isDone = false;
	std::jthread _thread; // last, so that it ends before anything it uses
};

} // namespace modules
