// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/IAudioOut.hpp"

struct SDL_AudioStream;

namespace audio
{

// The system's default output. SDL moves over to another device by itself, when the user picks one in the desktop's
// settings or unplugs this one.
class SdlAudioOut final : public IAudioOut
{
public:
	SdlAudioOut() = default;
	~SdlAudioOut() override { Stop(); }
	SdlAudioOut(const SdlAudioOut&) = delete;
	SdlAudioOut& operator=(const SdlAudioOut&) = delete;

	void Start(IAudioRenderer& renderer) override;
	void Stop() override;

private:
	SDL_AudioStream* _stream = nullptr;
};

} // namespace audio
