// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/IAudioOut.hpp"

#include <algorithm>
#include <vector>

namespace test
{

// A sound card that plays only when the test says so, and then at once
class FakeAudioOut final : public audio::IAudioOut
{
public:
	void Start(audio::IAudioRenderer& renderer) override { _renderer = &renderer; }
	void Stop() override { _renderer = nullptr; }
	bool IsStarted() const { return _renderer != nullptr; }

	// What is heard, valid until the next call
	std::span<const audio::StereoSample> Play(int sampleCount)
	{
		_audio.assign(static_cast<size_t>(sampleCount), {});
		if (_renderer != nullptr)
			_renderer->Render(_audio);
		return _audio;
	}

private:
	audio::IAudioRenderer* _renderer = nullptr;
	std::vector<audio::StereoSample> _audio;
};

} // namespace test
