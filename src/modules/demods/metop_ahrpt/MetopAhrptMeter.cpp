// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptMeter.hpp"

#include <algorithm>
#include <span>

namespace modules
{

constexpr double kFramesPerSecond = MetopAhrptDecoder::kSampleRate / MetopAhrptDecoder::kFrameSamples;

void MetopAhrptMeter::BeginRun(bool goesOn)
{
	_isHistoryOver |= !goesOn;
	_readings.batchCount = 0;
	_recentCount = 0;
	_time = 0;
	_secondBegin = 0;
}

void MetopAhrptMeter::EndRun()
{
	_recentCount = 0;
}

void MetopAhrptMeter::AddWindow(const MetopAhrptDecoder::Result& window, double time)
{
	_time = time;
	while (_time >= _secondBegin + 1)
		EndSecond();
	if (window.hasSignal)
	{
		_snrSum += window.snr;
		++_snrCount;
	}

	if (_recentCount == _recent.size())
		std::ranges::copy(std::span(_recent).subspan(1), _recent.begin());
	else
		++_recentCount;
	_recent[_recentCount - 1] = {.hasSignal = window.hasSignal, .snr = window.snr};

	_readings.symbols[_readings.batchCount % MetopAhrptReadings::kBatches] = window.symbols;
	++_readings.batchCount;
}

void MetopAhrptMeter::AddFrame(const MetopAhrptFrame& frame, uint64_t lostBefore)
{
	Recent& recent = _recent[_recentCount - 1];
	recent.receivedBits += frame.receivedBits;
	recent.wrongBits += frame.wrongBits;
	for (const int corrected : frame.corrected)
		recent.correctedBytes += corrected == bitstream::CcsdsFrameDecoder::kFailed ? kMostCorrected : corrected;
	recent.codewords += static_cast<int>(frame.corrected.size());

	if (!frame.isGood)
	{
		++_failedSinceGood;
		_lost += 1;
		return;
	}
	if (!_hasHistory || _isHistoryOver)
	{
		_readings.seconds = 0;
		_hasHistory = true;
		_isHistoryOver = false;
		_secondBegin = _time;
		_snrSum = 0;
		_snrCount = 0;
		_received = 0;
		_lost = 0;
	}
	else if (lostBefore > _failedSinceGood)
		AddDropout(static_cast<double>(lostBefore - _failedSinceGood));
	_received += 1;
	_failedSinceGood = 0;
	_secondsSinceGood = 0;
}

// Frames that nobody knew about until the signal was back. They are missing right before this place.
void MetopAhrptMeter::AddDropout(double frames)
{
	const double now = std::clamp((_time - _secondBegin) * kFramesPerSecond - _received - _lost, 0.0, frames);
	_lost += now;
	frames -= now;
	for (size_t i = _readings.seconds; i > 0 && frames > 0; --i)
	{
		MetopAhrptReadings::Second& second = _readings.history[i - 1];
		const double room = std::max(1.0 - second.received - second.lost, 0.0) * kFramesPerSecond;
		const double added = std::min(room, frames);
		second.lost += static_cast<float>(added / kFramesPerSecond);
		frames -= added;
	}
}

void MetopAhrptMeter::EndSecond()
{
	if (_hasHistory && !_isHistoryOver)
	{
		std::array<MetopAhrptReadings::Second, MetopAhrptReadings::kMostSeconds>& history = _readings.history;
		if (_readings.seconds == history.size())
			std::ranges::copy(std::span(history).subspan(1), history.begin());
		else
			++_readings.seconds;
		const auto share = [](double frames) { return static_cast<float>(std::min(frames / kFramesPerSecond, 1.0)); };
		history[_readings.seconds - 1] = {
			.hasSignal = _snrCount > 0,
			.snr = _snrCount > 0 ? static_cast<float>(_snrSum / _snrCount) : 0,
			.received = share(_received),
			.lost = share(_lost),
		};
		// Nothing is left of the pass
		if (++_secondsSinceGood > history.size())
		{
			_readings.seconds = 0;
			_hasHistory = false;
		}
	}
	_secondBegin += 1;
	_snrSum = 0;
	_snrCount = 0;
	_received = 0;
	_lost = 0;
}

const MetopAhrptReadings& MetopAhrptMeter::Read()
{
	const std::span<const Recent> second = std::span(_recent).first(_recentCount);
	const std::span<const Recent> halfSecond = second.last(std::min(kSnrWindows, second.size()));
	float snrSum = 0;
	int snrCount = 0;
	for (const Recent& recent : halfSecond)
	{
		snrSum += recent.hasSignal ? recent.snr : 0;
		snrCount += recent.hasSignal ? 1 : 0;
	}
	_readings.hasSignal = snrCount > 0;
	_readings.snr = snrCount > 0 ? snrSum / static_cast<float>(snrCount) : 0;

	Recent sum;
	for (const Recent& recent : second)
	{
		sum.receivedBits += recent.receivedBits;
		sum.wrongBits += recent.wrongBits;
		sum.correctedBytes += recent.correctedBytes;
		sum.codewords += recent.codewords;
	}
	_readings.receivedBits = sum.receivedBits;
	_readings.wrongBits = sum.wrongBits;
	_readings.correctedBytes =
		sum.codewords > 0 ? static_cast<float>(sum.correctedBytes) / static_cast<float>(sum.codewords) : 0;
	return _readings;
}

} // namespace modules
