// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "audio/Mixer.hpp"

#include <memory>

namespace audio
{

Mixer::Mixer(IAudioOut& output) : _output(output)
{
	_output.Start(*this);
}

Mixer::~Mixer()
{
	_output.Stop();
}

base::Ref<MixerInput> Mixer::AddInput()
{
	const auto input = base::MakeRef<MixerInput>();
	auto inputs = std::make_unique<Inputs>(_inputs.Get());
	inputs->push_back(input);
	_inputs.Replace(std::move(inputs));
	return input;
}

void Mixer::RemoveInput(const MixerInput& input)
{
	auto inputs = std::make_unique<Inputs>(_inputs.Get());
	std::erase_if(*inputs, [&input](const base::Ref<MixerInput>& other) { return other.Get() == &input; });
	_inputs.Replace(std::move(inputs));
}

void Mixer::Render(std::span<StereoSample> audio)
{
	_inputs.Read([audio](const Inputs& inputs)
	{
		for (const base::Ref<MixerInput>& input : inputs)
			input->MixInto(audio);
	});
}

} // namespace audio
