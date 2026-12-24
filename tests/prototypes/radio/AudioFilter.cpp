// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// From WFM's stereo channels at 384 kHz to audio at 48 kHz, without the pilot tone at 19 kHz
#include "Harness.hpp"
#include "dsp/Decimator.hpp"
#include "dsp/Resampler.hpp"

#include <memory>

int main()
{
	using harness::Complex;
	harness::Pin(0);
	constexpr size_t kPiece = 1920;
	std::vector<Complex> input(kPiece * 16);
	for (size_t i = 0; i < input.size(); ++i)
		input[i] = std::polar(0.3f, static_cast<float>(i % 1000) * 0.1f) + Complex(static_cast<float>(i % 7) * 0.01f, 0);
	std::vector<Complex> output(kPiece);
	std::vector<Complex> middle(kPiece);
	std::vector<harness::Variant> variants;
	const auto direct = std::make_shared<dsp::Resampler>(384e3, 48e3, 15e3, 19e3, kPiece);
	const auto add = [&](std::string name, auto process)
	{
		variants.push_back({std::move(name), [&, process]
		{
			for (size_t i = 0; i < input.size(); i += kPiece)
				process(std::span<const Complex>(input).subspan(i, kPiece));
		}});
	};
	add("A resampler alone", [&, direct](std::span<const Complex> samples) { direct->Process(samples, output.data()); });
	for (const int factor : {2, 4})
	{
		const auto decimator = std::make_shared<dsp::Decimator>(384e3, factor, 19e3);
		const auto resampler = std::make_shared<dsp::Resampler>(384e3 / factor, 48e3, 15e3, 19e3, kPiece);
		add("B decimation by " + std::to_string(factor) + " first",
			[&, decimator, resampler](std::span<const Complex> samples)
			{
				const int count = decimator->Process(samples, middle.data());
				resampler->Process(std::span<const Complex>(middle).first(static_cast<size_t>(count)), output.data());
			});
	}
	harness::Compare("Audio filter, cycles per sample at 384 kHz", variants, input.size(), 384e3, 100);
}
