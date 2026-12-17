// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "audio/SdlAudioOut.hpp"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <algorithm>
#include <array>
#include <cstdio>

namespace audio
{

static void SDLCALL RenderForSdl(void* renderer, SDL_AudioStream* stream, int wantedBytes, int)
{
	std::array<StereoSample, 512> audio;
	constexpr int kSampleBytes = sizeof(StereoSample);
	int wantedSamples = (wantedBytes + kSampleBytes - 1) / kSampleBytes;
	while (wantedSamples > 0)
	{
		const std::span<StereoSample> piece =
			std::span(audio).first(std::min(audio.size(), static_cast<size_t>(wantedSamples)));
		std::ranges::fill(piece, StereoSample());
		static_cast<IAudioRenderer*>(renderer)->Render(piece);
		SDL_PutAudioStreamData(stream, piece.data(), static_cast<int>(piece.size_bytes()));
		wantedSamples -= static_cast<int>(piece.size());
	}
}

// The spectrum and the recordings work without it, so this doesn't stop the app
static void ReportMissingSound() { std::fprintf(stderr, "imsdr: no sound: %s\n", SDL_GetError()); }

void SdlAudioOut::Start(IAudioRenderer& renderer)
{
	if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
	{
		ReportMissingSound();
		return;
	}
	constexpr SDL_AudioSpec kFormat = {.format = SDL_AUDIO_F32, .channels = 2, .freq = kSampleRate};
	_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &kFormat, RenderForSdl, &renderer);
	if (_stream == nullptr || !SDL_ResumeAudioStreamDevice(_stream))
		ReportMissingSound();
	if (_stream == nullptr)
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void SdlAudioOut::Stop()
{
	if (_stream == nullptr)
		return;
	// Closes the device too, and waits for the callback
	SDL_DestroyAudioStream(_stream);
	_stream = nullptr;
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

} // namespace audio
