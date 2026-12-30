// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptFrames.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>

namespace modules
{

// What the decoder's window shows of the signal
struct MetopAhrptReadings
{
	struct Second
	{
		bool hasSignal = false;
		float snr = 0; // Es/N0 in dB
		// Shares of the frames that were sent. Where both are 0, nobody knows yet: the signal may have ended.
		float received = 0;
		float lost = 0;
	};

	using Symbols = std::array<std::complex<int16_t>, MetopAhrptDecoder::kSymbolCount>;

	static constexpr size_t kMostSeconds = 15 * 60;
	static constexpr size_t kBatches = 4;

	bool hasSignal = false; // in the last half second. If not, only the history and the symbols mean something.
	float snr = 0; // Es/N0 in dB, over half a second
	// Over the last second. Without any bits, there is nothing to say about the errors.
	int receivedBits = 0;
	int wrongBits = 0; // on the channel, before any correction
	float correctedBytes = 0; // in each codeword, on average. One that failed counts as many as can be corrected.

	// Begins with the first good frame. Once it is full, the oldest seconds go.
	std::array<Second, kMostSeconds> history;
	size_t seconds = 0;

	// Those of the latest windows. The one with the number n, counted from the start of the run, is at n % kBatches.
	std::array<Symbols, kBatches> symbols;
	uint32_t batchCount = 0;
};

// Makes the readings from what the chain finds
class MetopAhrptMeter final
{
public:
	// goesOn: the history does too, as it is still the same reception
	void BeginRun(bool goesOn);
	void EndRun();
	// time: how far into the run it reaches, in seconds
	void AddWindow(const MetopAhrptDecoder::Result& window, double time);
	void AddFrame(const MetopAhrptFrame& frame, uint64_t lostBefore);

	const MetopAhrptReadings& Read();

private:
	static constexpr int kMostCorrected = 16; // bytes in a codeword
	static constexpr size_t kWindowsPerSecond = 16;
	static constexpr size_t kSnrWindows = kWindowsPerSecond / 2;

	// What one window, and the frames that came with it, say
	struct Recent
	{
		bool hasSignal = false;
		float snr = 0;
		int receivedBits = 0;
		int wrongBits = 0;
		int correctedBytes = 0;
		int codewords = 0;
	};

	void EndSecond();
	void AddDropout(double frames);

	MetopAhrptReadings _readings;
	std::array<Recent, kWindowsPerSecond> _recent; // the latest is at _recentCount - 1
	size_t _recentCount = 0;

	bool _hasHistory = false; // it has begun
	bool _isHistoryOver = false; // the next good frame begins another one
	double _time = 0;
	double _secondBegin = 0;
	double _snrSum = 0; // of this second
	int _snrCount = 0;
	double _received = 0; // frames of this second
	double _lost = 0;
	uint64_t _failedSinceGood = 0;
	size_t _secondsSinceGood = 0;
};

} // namespace modules
