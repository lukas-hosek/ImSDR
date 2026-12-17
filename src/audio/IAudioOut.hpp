// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <span>

namespace audio
{

// Of everything in ImSDR that is sound, also of recordings
constexpr int kSampleRate = 48'000;

// 1 is the full scale
struct StereoSample
{
	float left = 0;
	float right = 0;
};

// Calculates the audio that is played next
class IAudioRenderer
{
public:
	virtual ~IAudioRenderer() = default;

	// Audio thread: must not wait for anything. The audio is silent before.
	virtual void Render(std::span<StereoSample> audio) = 0;
};

// The sound card
class IAudioOut
{
public:
	virtual ~IAudioOut() = default;

	// Asks for audio from now on. Without a sound card, it never does.
	virtual void Start(IAudioRenderer& renderer) = 0;
	// Once it returns, the renderer isn't used any more
	virtual void Stop() = 0;
};

} // namespace audio
