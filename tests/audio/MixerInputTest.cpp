// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "audio/MixerInput.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

using audio::kSampleRate;
using audio::MixerInput;
using audio::StereoSample;

constexpr float kAmplitude = 0.5f;
constexpr int kTonePeriod = 48; // samples, so 1 kHz
constexpr double kToneStep = 2 * std::numbers::pi / kTonePeriod;

static const std::vector<float>& TonePeriod()
{
	static const std::vector<float> period = []
	{
		std::vector<float> samples;
		for (int i = 0; i < kTonePeriod; ++i)
			samples.push_back(kAmplitude * static_cast<float>(std::sin(i * kToneStep)));
		return samples;
	}();
	return period;
}

// A radio that receives a tone, and a sound card that plays it, each with a clock of its own
class PlaybackSimulation final
{
public:
	// clockError: how much faster the radio's clock is
	PlaybackSimulation(double clockError, double blockSeconds)
		: _clockRatio(1 + clockError), _blockSeconds(blockSeconds)
	{
	}

	// Both go on until this time of the sound card's clock
	void RunUntil(double seconds)
	{
		while (std::min(_nextWrite, _nextRead) < seconds)
		{
			if (_nextWrite <= _nextRead)
				WriteBlock();
			else
				ReadChunk();
		}
	}

	void StopRadio() { _nextWrite = 1e12; }
	void StartRadio() { _nextWrite = _nextRead; }
	void StopSoundCard() { _nextRead = 1e12; }
	void StartSoundCard() { _nextRead = _nextWrite; }

	// How far the pitch of any chunk was from what the radio sent, since the last time
	double TakeWorstDetuning() { return std::exchange(_worstDetuning, 0.0); }
	// Since the last time. A tone without a click satisfies x[n] = 2 cos(step) x[n-1] - x[n-2].
	float TakeWorstClick() { return std::exchange(_worstClick, 0.0f); }
	// The highest and the lowest level of the queue since the last time
	std::pair<float, float> TakeFillRange() { return std::exchange(_fillRange, {1.0f, 0.0f}); }

	double Time() const { return std::min(_nextWrite, _nextRead); }
	MixerInput& Input() { return *_input; }
	const std::vector<StereoSample>& LastChunk() const { return _chunk; }

private:
	void WriteBlock()
	{
		// Not always the same number of samples, as with a real radio
		const int64_t endOfBlock = std::llround(static_cast<double>(++_writtenBlocks) * _blockSeconds * kSampleRate);
		_block.clear();
		for (; _writtenSamples < endOfBlock; ++_writtenSamples)
		{
			const float sample = TonePeriod()[static_cast<size_t>(_writtenSamples % kTonePeriod)];
			_block.push_back({sample, -sample});
		}
		_input->Write(_block);
		_nextWrite += _blockSeconds / _clockRatio;
		NoteFill();
	}

	void ReadChunk()
	{
		std::ranges::fill(_chunk, StereoSample());
		NoteFill();
		_input->MixInto(_chunk);
		NoteFill();
		for (const StereoSample& sample : _chunk)
		{
			const float predicted = _toneFactor * _last - _beforeLast;
			_worstClick = std::max(_worstClick, std::abs(sample.left - predicted));
			_worstClick = std::max(_worstClick, std::abs(sample.left + sample.right));
			_beforeLast = std::exchange(_last, sample.left);
		}
		NotePitch();
		_nextRead += static_cast<double>(_chunk.size()) / kSampleRate;
	}

	void NotePitch()
	{
		// Over the whole periods that fit into a chunk
		const size_t count = _chunk.size() / kTonePeriod * kTonePeriod;
		std::complex<double> sum;
		for (size_t i = 0; i < count; ++i)
			sum += static_cast<double>(_chunk[i].left) * std::polar(1.0, -kToneStep * static_cast<double>(i));
		const double phase = std::arg(sum);
		const double advance = std::remainder(phase - _lastPhase - kToneStep * static_cast<double>(_chunk.size()),
			2 * std::numbers::pi);
		_lastPhase = phase;
		const double pitch = 1 + advance / (kToneStep * static_cast<double>(_chunk.size()));
		_worstDetuning = std::max(_worstDetuning, std::abs(pitch / _clockRatio - 1));
	}

	void NoteFill()
	{
		_fillRange.first = std::min(_fillRange.first, _input->Fill());
		_fillRange.second = std::max(_fillRange.second, _input->Fill());
	}

	const double _clockRatio;
	const double _blockSeconds;
	const base::Ref<MixerInput> _input = base::MakeRef<MixerInput>();
	std::vector<StereoSample> _block;
	std::vector<StereoSample> _chunk = std::vector<StereoSample>(1024);
	double _nextWrite = 0;
	double _nextRead = 0;
	int64_t _writtenBlocks = 0;
	int64_t _writtenSamples = 0;
	const float _toneFactor = 2 * static_cast<float>(std::cos(kToneStep));
	float _last = 0;
	float _beforeLast = 0;
	float _worstClick = 0;
	double _lastPhase = 0;
	double _worstDetuning = 0;
	std::pair<float, float> _fillRange = {1.0f, 0.0f};
};

// The pitch changes by up to 0.5%, and the resampler isn't perfect
constexpr float kNoClick = 1e-4f;
constexpr double kLongestBlock = 0.065536; // a USB transfer of the HackRF at 2 MS/s

TEST(AudioPlaysForAnHourWithTwoClocks)
{
	constexpr int kMinutes = test::kHasSanitizer ? 11 : 60;
	for (const double clockError : {200e-6, -200e-6})
	{
		PlaybackSimulation playback(clockError, kLongestBlock);
		playback.RunUntil(5 * 60);
		// What is heard of the start isn't a click, see below
		playback.TakeWorstClick();
		playback.TakeWorstDetuning();
		playback.TakeFillRange();
		playback.RunUntil(10 * 60);
		const auto [lowest, highest] = playback.TakeFillRange();
		CHECK_NEAR((lowest + highest) / 2, 0.5, 0.01);
		// Not much more than the length of a block
		CHECK_NEAR(highest - lowest, (kLongestBlock + 1024.0 / kSampleRate) / 0.25, 0.02);

		playback.RunUntil((kMinutes - 1) * 60);
		playback.TakeFillRange();
		playback.RunUntil(kMinutes * 60);
		const auto [lowestAtTheEnd, highestAtTheEnd] = playback.TakeFillRange();
		CHECK_NEAR(lowestAtTheEnd, lowest, 0.01);
		CHECK_NEAR(highestAtTheEnd, highest, 0.01);
		CHECK(playback.TakeWorstClick() < kNoClick);
		// A third of a cent
		CHECK(playback.TakeWorstDetuning() < 2e-4);
	}
}

TEST(AudioFollowsTheClockWithBlocksOfAnyLength)
{
	for (const double blockSeconds : {0.001, 0.0065536, 0.1})
	{
		for (const double clockError : {0.0, 1000e-6, -1000e-6})
		{
			if (test::kHasSanitizer && clockError <= 0)
				continue;
			PlaybackSimulation playback(clockError, blockSeconds);
			playback.RunUntil(1);
			playback.TakeWorstClick();
			playback.RunUntil(250);
			CHECK(playback.TakeWorstClick() < kNoClick);
			playback.TakeFillRange();
			playback.RunUntil(280);
			const auto [lowest, highest] = playback.TakeFillRange();
			CHECK_NEAR((lowest + highest) / 2, 0.5, 0.02);
		}
	}
}

TEST(AudioStartsAfterHalfTheQueue)
{
	for (const size_t blockSamples : {100u, 3000u, 6000u})
	{
		const auto input = base::MakeRef<MixerInput>();
		std::vector<StereoSample> mix(12000);
		input->MixInto(mix);
		input->Write(std::vector<StereoSample>(blockSamples, {1, -1}));
		CHECK_NEAR(input->Fill() * 12000, 6000 + static_cast<double>(blockSamples) / 2, 30);
		input->MixInto(mix);
		const auto first = std::ranges::find_if(mix, [](const StereoSample& sample) { return sample.left > 0; });
		CHECK_NEAR(static_cast<double>(first - mix.begin()), 6000 - static_cast<double>(blockSamples) / 2, 30);
	}
}

TEST(AudioFadesInAgainAfterItRanDry)
{
	const auto input = base::MakeRef<MixerInput>();
	std::vector<StereoSample> mix(12000);
	for (int round = 0; round < 2; ++round)
	{
		input->Write(std::vector<StereoSample>(1000, {1, 1}));
		std::ranges::fill(mix, StereoSample());
		input->MixInto(mix);
		const auto first = std::ranges::find_if(mix, [](const StereoSample& sample) { return sample.left > 0; });
		CHECK(first + 400 < mix.end());
		// Over 5 ms, longer than the resampler takes to start
		CHECK_NEAR(first[120].left, 0.5f, 0.1f);
		CHECK_NEAR(first[400].left, 1.0f, 0.01f);
		CHECK_EQUAL(input->Fill(), 0.0f);
	}
}

TEST(AudioFadesOutForGood)
{
	const auto input = base::MakeRef<MixerInput>();
	input->Write(std::vector<StereoSample>(6000, {1, 1}));
	std::vector<StereoSample> mix(7000);
	input->MixInto(mix);
	CHECK_EQUAL(mix.back().left, 1.0f);
	input->FadeOut();
	// As a radio's thread does with new settings
	input->SetGain(0.5f);
	input->Write(std::vector<StereoSample>(6000, {1, 1}));
	std::vector<StereoSample> faded(4000);
	input->MixInto(faded);
	CHECK(faded[0].left > 0.9f);
	CHECK_EQUAL(faded[300].left, 0.0f);
	CHECK_EQUAL(faded.back().left, 0.0f);
}

TEST(AudioOfTheRunBeforeIsGone)
{
	const auto input = base::MakeRef<MixerInput>();
	input->Write(std::vector<StereoSample>(1000, {1, 1}));
	std::vector<StereoSample> mix(12000);
	input->MixInto(mix);
	input->Write(std::vector<StereoSample>(1000));
	std::ranges::fill(mix, StereoSample());
	input->MixInto(mix);
	CHECK(std::ranges::all_of(mix, [](const StereoSample& sample) { return sample.left == 0 && sample.right == 0; }));
}

TEST(AudioFadesOutAndComesBack)
{
	PlaybackSimulation playback(0, 0.02);
	playback.RunUntil(10);
	playback.TakeWorstClick();
	playback.StopRadio();
	playback.RunUntil(10.5);
	// The audio that was left, with its end faded out
	CHECK(playback.TakeWorstClick() < 0.01f);
	CHECK_EQUAL(playback.Input().Fill(), 0.0f);
	CHECK_EQUAL(playback.LastChunk().back().left, 0.0f);

	playback.StartRadio();
	playback.TakeFillRange();
	playback.RunUntil(11);
	playback.TakeWorstClick();
	playback.RunUntil(20);
	CHECK(playback.TakeWorstClick() < kNoClick);
	const auto [lowest, highest] = playback.TakeFillRange();
	CHECK(lowest > 0.3f);
	CHECK(highest < 0.7f);
}

TEST(AudioHasOneHoleAfterTheSoundCardStalled)
{
	PlaybackSimulation playback(0, 0.02);
	playback.RunUntil(10);
	playback.StopSoundCard();
	playback.RunUntil(12);
	CHECK(playback.Input().Fill() > 0.85f);
	playback.StartSoundCard();
	// What was in the queue, and the hole
	playback.RunUntil(12.3);
	playback.TakeWorstClick();
	playback.TakeFillRange();
	playback.RunUntil(30);
	CHECK(playback.TakeWorstClick() < kNoClick);
	const auto [lowest, highest] = playback.TakeFillRange();
	CHECK(lowest > 0.3f);
	CHECK(highest < 0.7f);
}

TEST(GainChangesWithoutAClick)
{
	PlaybackSimulation playback(0, 0.02);
	playback.RunUntil(1);
	const auto loudness = [&playback]
	{
		float highest = 0;
		for (const StereoSample& sample : playback.LastChunk())
			highest = std::max(highest, sample.left);
		return highest;
	};
	CHECK_NEAR(loudness(), kAmplitude, 0.001);
	playback.TakeWorstClick();
	for (const float gain : {0.2f, 0.0f, 1.0f, 0.5f})
	{
		playback.Input().SetGain(gain);
		const double start = playback.Time();
		playback.RunUntil(start + 0.1);
		CHECK_NEAR(loudness(), gain * kAmplitude, 0.001);
	}
	CHECK(playback.TakeWorstClick() < 0.005f);
}
