// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "audio/Mixer.hpp"
#include "support/FakeAudioOut.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <atomic>
#include <thread>

using audio::Mixer;
using audio::MixerInput;
using audio::StereoSample;

// Several writes, so that the silence before them has passed at the end of 500 ms
static void FillWith(MixerInput& input, StereoSample sample)
{
	for (int i = 0; i < 3; ++i)
		input.Write(std::vector<StereoSample>(2000, sample));
}

TEST(MixerAddsItsInputs)
{
	test::FakeAudioOut output;
	Mixer mixer(output);
	const auto isAll = [](std::span<const StereoSample> audio, float left, float right)
	{
		return std::ranges::all_of(audio, [left, right](const StereoSample& sample)
		{
			return std::abs(sample.left - left) < 1e-4f && std::abs(sample.right - right) < 1e-4f;
		});
	};
	CHECK(isAll(output.Play(1000), 0, 0));

	const base::Ref<MixerInput> first = mixer.AddInput();
	const base::Ref<MixerInput> second = mixer.AddInput();
	FillWith(*first, {0.5f, 0});
	FillWith(*second, {0.25f, -0.125f});
	output.Play(6000);
	CHECK(isAll(output.Play(1000), 0.75f, -0.125f));
	first->SetGain(0);
	output.Play(300);
	CHECK(isAll(output.Play(1000), 0.25f, -0.125f));
	CHECK_EQUAL(mixer.InputCount(), 2u);
	mixer.RemoveInput(*second);
	CHECK_EQUAL(mixer.InputCount(), 1u);
	CHECK(isAll(output.Play(1000), 0, 0));
	// The other one is still there
	FillWith(*first, {0.5f, 0});
	first->SetGain(1);
	output.Play(300);
	CHECK(isAll(output.Play(500), 0.5f, 0));
}

TEST(MixerStopsItsOutput)
{
	test::FakeAudioOut output;
	{
		const Mixer mixer(output);
		CHECK(output.IsStarted());
	}
	CHECK(!output.IsStarted());
}

// The sound card never waits while radios come, write and go
TEST(MixerInputsComeAndGoWhileItPlays)
{
	test::FakeAudioOut output;
	Mixer mixer(output);
	const base::Ref<MixerInput> steady = mixer.AddInput();
	std::atomic<bool> isDone = false;
	std::jthread soundCard([&]
	{
		while (!isDone)
			output.Play(64);
	});
	std::jthread radio([&]
	{
		while (!isDone)
			steady->Write(std::vector<StereoSample>(100, {0.1f, 0.1f}));
	});
	for (int i = 0; i < 500; ++i)
	{
		const base::Ref<MixerInput> input = mixer.AddInput();
		input->Write(std::vector<StereoSample>(100, {0.1f, 0.1f}));
		input->SetGain(0.5f);
		mixer.RemoveInput(*input);
	}
	isDone = true;
}
