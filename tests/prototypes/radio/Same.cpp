// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// What a radio makes of a recording, to compare two versions of the code with the same samples:
// Same <cf32 file> <sample rate> <centre> <output prefix> <frequency>...
#include "base/Simd.hpp"
#include "modules/demods/radio/RadioChain.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
	base::FlushTinyNumbersToZero();
	std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
	std::vector<std::complex<float>> samples(static_cast<size_t>(file.tellg()) / sizeof(std::complex<float>));
	file.seekg(0);
	file.read(reinterpret_cast<char*>(samples.data()),
		static_cast<std::streamsize>(samples.size() * sizeof(samples[0])));
	const double sampleRate = std::atof(argv[2]);
	constexpr size_t kBlock = 50'000;
	for (int i = 5; i < argc; ++i)
	{
		modules::RadioChain chain({.sampleRate = sampleRate, .maxBlockSamples = kBlock});
		std::ofstream audio(std::string(argv[4]) + argv[i] + ".cf32", std::ios::binary);
		std::string stereo;
		for (size_t start = 0; start + kBlock <= samples.size(); start += kBlock)
		{
			chain.Process(std::span(samples).subspan(start, kBlock), std::atof(argv[i]) - std::atof(argv[3]), {});
			const auto channels = chain.AudioSamples();
			audio.write(reinterpret_cast<const char*>(channels.data()),
				static_cast<std::streamsize>(channels.size_bytes()));
			if (start / kBlock % 4 == 0)
				stereo += chain.IsStereo() ? 'S' : '.';
		}
		std::printf("%s MHz: %s\n", argv[i], stereo.c_str());
	}
}
