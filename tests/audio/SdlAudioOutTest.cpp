// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "audio/SdlAudioOut.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <SDL3/SDL_hints.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using audio::StereoSample;

// Counts its samples
class CountingRenderer final : public audio::IAudioRenderer
{
public:
	void Render(std::span<StereoSample> audio) override
	{
		for (StereoSample& sample : audio)
		{
			isSilentBefore = isSilentBefore && sample.left == 0 && sample.right == 0;
			const float value = static_cast<float>(count % 1000) / 1000;
			sample = {value, -value};
			++count;
		}
	}

	std::atomic<int> count = 0;
	std::atomic<bool> isSilentBefore = true;
};

static void WaitForSamples(const CountingRenderer& renderer, int count)
{
	for (int round = 0; round < 5000 && renderer.count < count; ++round)
		std::this_thread::sleep_for(1ms);
	CHECK(renderer.count >= count);
}

// SDL's driver that writes the audio into a file, in place of the sound card
TEST(SdlPlaysWhatIsRendered)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path file = folder.Path() / "audio.raw";
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
	SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, file.c_str());
	audio::SdlAudioOut output;
	CountingRenderer renderer;
	output.Start(renderer);
	WaitForSamples(renderer, 10'000);
	output.Stop();
	CHECK(renderer.isSilentBefore);
	const int count = renderer.count;
	std::this_thread::sleep_for(50ms);
	CHECK_EQUAL(renderer.count.load(), count);

	std::ifstream stream(file, std::ios::binary);
	const std::string bytes{std::istreambuf_iterator<char>(stream), {}};
	std::vector<StereoSample> audio(bytes.size() / sizeof(StereoSample));
	std::memcpy(audio.data(), bytes.data(), audio.size() * sizeof(StereoSample));
	std::erase_if(audio, [](const StereoSample& sample) { return sample.left == 0; });
	CHECK(audio.size() >= 5000);
	for (size_t i = 1; i < audio.size(); ++i)
	{
		const float step = audio[i].left - audio[i - 1].left;
		// Every 1000th one is zero, and was left out
		if (std::abs(step - 0.001f) > 1e-6f && std::abs(step + 0.998f) > 1e-6f)
			test::ReportFailure("samples are missing");
		CHECK_EQUAL(audio[i].right, -audio[i].left);
	}

	// Again, as often as needed
	output.Start(renderer);
	WaitForSamples(renderer, count + 1000);
	output.Stop();
	SDL_ResetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE);
	SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
}

TEST(WithoutSoundTheAppGoesOn)
{
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "nothing");
	audio::SdlAudioOut output;
	CountingRenderer renderer;
	output.Start(renderer);
	output.Stop();
	CHECK_EQUAL(renderer.count.load(), 0);
	SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
}
