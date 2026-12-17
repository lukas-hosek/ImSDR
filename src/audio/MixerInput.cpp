// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "audio/MixerInput.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace audio
{

// What humans hear, of which the resampler leaves a little room to half the sample rate
constexpr double kAudioPassband = 20'000;

// The level of the queue jumps up and down with each block that arrives or is played, so only its average counts.
// The correction follows it slowly, because a quick change could be heard as a wobbling pitch.
constexpr double kSmoothingSeconds = 1;
constexpr double kFollowingSeconds = 50;
// Higher than the error of any clock
constexpr double kMaxClockError = 0.001;
constexpr double kMaxStretch = 0.005;

// A jump of the volume would click
constexpr size_t kFadeSamples = kSampleRate / 200;
constexpr float kGainStep = 1.0f / kFadeSamples;

MixerInput::MixerInput() : _resampler(kSampleRate, kSampleRate, kAudioPassband, kPieceSamples)
{
	assert(static_cast<size_t>(_resampler.MaxOutputSamples()) <= _resampled.size());
}

void MixerInput::Write(std::span<const StereoSample> audio)
{
	if (_isPlaying.load(std::memory_order_acquire))
	{
		if (!MakeRoom(audio.size()))
			return;
		FollowClock(audio.size());
	}
	else
	{
		// Silence first, so that the queue is half full on average from the beginning
		const size_t wanted = kTargetSamples - std::min(kTargetSamples, audio.size() / 2);
		for (size_t count = _queue.Size(); count < wanted; ++count)
			_queue.TryPush({});
		_isDropping = false;
		_delayError = 0;
		_resampler.Reset();
	}

	while (!audio.empty())
	{
		const size_t count = std::min(audio.size(), kPieceSamples);
		Push(audio.first(count));
		audio = audio.subspan(count);
	}
	_isPlaying.store(true, std::memory_order_release);
}

// Once something doesn't fit, everything is dropped until the queue is half full again. That makes one hole in the
// audio, where it would otherwise stay full and lose a part of every block.
bool MixerInput::MakeRoom(size_t sampleCount)
{
	const size_t size = _queue.Size();
	// The resampler may make a little more of it
	if (size + sampleCount + sampleCount / 50 > _queue.Capacity())
		_isDropping = true;
	else if (size + sampleCount / 2 <= kTargetSamples)
		_isDropping = false;
	return !_isDropping;
}

void MixerInput::FollowClock(size_t sampleCount)
{
	const double duration = static_cast<double>(sampleCount) / kSampleRate;
	// Between the level before this block and that after it
	const double size = static_cast<double>(_queue.Size()) + static_cast<double>(sampleCount) / 2;
	const double error = (size - kTargetSamples) / kSampleRate;
	_delayError += (1 - std::exp(-duration / kSmoothingSeconds)) * (error - _delayError);

	// A controller with a proportional and an integral part, tuned to reach its aim without overshooting
	constexpr double kIntegralGain = 1 / (kFollowingSeconds * kFollowingSeconds);
	constexpr double kProportionalGain = 2 / kFollowingSeconds;
	_clockError = std::clamp(_clockError + kIntegralGain * _delayError * duration, -kMaxClockError, kMaxClockError);
	const double excess = kProportionalGain * _delayError + _clockError;
	_resampler.SetCorrection(1 - std::clamp(excess, -kMaxStretch, kMaxStretch));
}

void MixerInput::Push(std::span<const StereoSample> piece)
{
	// The resampler works on complex numbers, and a pair of channels is just as good
	std::ranges::transform(piece, _piece.begin(),
		[](const StereoSample& sample) { return std::complex<float>(sample.left, sample.right); });
	const int count = _resampler.Process(std::span(_piece).first(piece.size()), _resampled.data());
	for (const std::complex<float>& sample : std::span(_resampled).first(static_cast<size_t>(count)))
		_queue.TryPush({sample.real(), sample.imag()});
}

void MixerInput::MixInto(std::span<StereoSample> mix)
{
	if (!_isPlaying.load(std::memory_order_acquire))
		return;
	const size_t count = std::min(_queue.Size(), mix.size());
	const bool runsDry = count < mix.size();
	const size_t fadeSamples = std::min(count, kFadeSamples);
	const float wantedGain = _gain.load(std::memory_order_relaxed);
	for (size_t i = 0; i < count; ++i)
	{
		const StereoSample sample = *_queue.TryPop();
		_currentGain += std::clamp(wantedGain - _currentGain, -kGainStep, kGainStep);
		float gain = _currentGain;
		if (runsDry && count - i < fadeSamples)
			gain *= static_cast<float>(count - i) / static_cast<float>(fadeSamples);
		mix[i].left += gain * sample.left;
		mix[i].right += gain * sample.right;
	}
	if (runsDry)
		_isPlaying.store(false, std::memory_order_release);
}

} // namespace audio
