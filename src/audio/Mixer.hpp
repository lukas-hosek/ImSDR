// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/MixerInput.hpp"
#include "base/Snapshot.hpp"

#include <vector>

namespace audio
{

// Mixes all radios into the one output. Everything but Render() is for the main thread.
class Mixer final : public IAudioRenderer
{
public:
	// The output has to outlive the mixer
	explicit Mixer(IAudioOut& output);
	~Mixer() override;
	Mixer(const Mixer&) = delete;
	Mixer& operator=(const Mixer&) = delete;

	base::Ref<MixerInput> AddInput();
	void RemoveInput(const MixerInput& input);
	[[nodiscard]] size_t InputCount() const { return _inputs.Get().size(); }

	void Render(std::span<StereoSample> audio) override;

private:
	using Inputs = std::vector<base::Ref<MixerInput>>;

	IAudioOut& _output;
	base::Snapshot<Inputs> _inputs;
};

} // namespace audio
