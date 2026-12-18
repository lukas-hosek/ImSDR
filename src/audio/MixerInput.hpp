// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/IAudioOut.hpp"
#include "base/RefCounted.hpp"
#include "base/SpscQueue.hpp"
#include "dsp/Resampler.hpp"

#include <array>
#include <atomic>
#include <complex>
#include <cstdint>

namespace audio
{

// One radio's way into the mix: a queue that is kept half full. The clocks of the SDR and the sound card never match
// exactly, so the audio is stretched or shortened by a tiny amount that nobody can hear.
class MixerInput final : public base::RefCounted
{
public:
	MixerInput();

	// Processing thread: never waits, what doesn't fit is dropped. One call for each block of the signal, so that the
	// calls come at regular times. A block may last up to 125 ms.
	void Write(std::span<const StereoSample> audio);
	// Any thread. 0 = muted
	void SetGain(float gain) { _gain.store(gain, std::memory_order_relaxed); }
	// Any thread: for good, whatever SetGain() says afterwards, as before the input is removed
	void FadeOut() { _isFadingOut.store(true, std::memory_order_relaxed); }
	// Any thread: from 0 to 1
	float Fill() const { return static_cast<float>(_queue.Size()) / static_cast<float>(_queue.Capacity()); }

	// Audio thread: adds the audio to the mix
	void MixInto(std::span<StereoSample> mix);

private:
	// Half of it is the delay of the audio. A USB transfer of the HackRF may last 65 ms, and threads can be late.
	static constexpr size_t kQueueSamples = kSampleRate / 4;
	static constexpr size_t kTargetSamples = kQueueSamples / 2;
	static constexpr size_t kPieceSamples = 1024;

	bool MakeRoom(size_t sampleCount);
	void FollowClock(size_t sampleCount);
	void Push(std::span<const StereoSample> piece);

	base::SpscQueue<StereoSample> _queue{kQueueSamples};
	std::atomic<float> _gain = 1;
	std::atomic<bool> _isFadingOut = false;
	// Playing ends when the queue runs dry, and begins again with the next block. Each thread writes only its own
	// counter, so that a block that comes just as the queue runs dry isn't left waiting: it plays when there are more
	// blocks than there were when the queue ran dry.
	std::atomic<uint32_t> _blockCount = 0; // processing thread
	std::atomic<uint32_t> _blockCountWhenDry = 0; // audio thread

	// Processing thread
	dsp::Resampler _resampler;
	std::array<std::complex<float>, kPieceSamples> _piece;
	std::array<std::complex<float>, kPieceSamples + kPieceSamples / 50> _resampled;
	bool _isDropping = false;
	double _delayError = 0; // smoothed, in seconds: positive if there is too much in the queue
	double _clockError = 0; // the part of the correction that stays: 0.0001 if the signal's clock is 100 ppm too fast
	size_t _fadeInSamplesLeft = 0; // of the audio after the silence that starts the queue anew

	// Audio thread
	float _currentGain = 0;
};

} // namespace audio
