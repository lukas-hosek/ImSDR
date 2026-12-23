// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// How much each mode of a radio needs, alone and with several radios at once, each on a core of its own:
// Chains <sample rate> <radios> <seconds of signal> [mode]
#include "Harness.hpp"
#include "base/Simd.hpp"
#include "modules/demods/radio/RadioChain.hpp"

#include <atomic>
#include <barrier>
#include <cstdlib>
#include <cstring>
#include <thread>

int main(int argc, char** argv)
{
	const double sampleRate = argc > 1 ? std::atof(argv[1]) : 10e6;
	const int radios = argc > 2 ? std::atoi(argv[2]) : 1;
	const double seconds = argc > 3 ? std::atof(argv[3]) : 2;
	const char* const only = argc > 4 ? argv[4] : "";
	const std::vector<harness::Complex> band = harness::MakeBand(sampleRate);
	const size_t blockSamples = band.size() / 16; // 62,500 at 10 MS/s, about what the Airspy sends
	const std::vector<double> offsets = {0.05, 0.1, -0.12, 0.22, -0.2, 0.3};

	std::printf("%-6s %14s %14s %8s %11s\n", "mode", "cycles/sample", "instructions", "IPC", "% of core");
	for (const modules::RadioMode mode : modules::kRadioModes)
	{
		if (*only != 0 && modules::ModeName(mode) != std::string_view(only))
			continue;
		std::vector<double> cycles(static_cast<size_t>(radios));
		std::vector<double> instructions(cycles.size());
		std::barrier start(radios);
		std::vector<std::jthread> threads;
		for (int r = 0; r < radios; ++r)
		{
			threads.emplace_back([&, r]
			{
				harness::Pin(r); // 0 to 5 are cores of their own, 6 to 11 their second threads
				base::FlushTinyNumbersToZero();
				modules::RadioChain chain(
					{.sampleRate = sampleRate, .maxBlockSamples = static_cast<int>(blockSamples)});
				const modules::RadioSettings settings = {.mode = mode};
				const double share = mode == modules::RadioMode::Wfm ? offsets[static_cast<size_t>(r) % 6] : 0.15;
				const double offset = std::round(share * sampleRate / 10) * 10;
				const auto play = [&](int rounds)
				{
					for (int round = 0; round < rounds; ++round)
						for (size_t i = 0; i + blockSamples <= band.size(); i += blockSamples)
							chain.Process(std::span(band).subspan(i, blockSamples), offset, settings);
				};
				play(4);
				const harness::Counter cycleCounter;
				const harness::Counter instructionCounter(PERF_COUNT_HW_INSTRUCTIONS);
				start.arrive_and_wait();
				pthread_setname_np(pthread_self(), "radio"); // for perf report --comm radio
				const uint64_t startCycles = cycleCounter.Read();
				const uint64_t startInstructions = instructionCounter.Read();
				const int rounds = std::max(1, static_cast<int>(seconds * 10));
				play(rounds);
				const double samples = static_cast<double>(rounds) * static_cast<double>(blockSamples * 16);
				cycles[static_cast<size_t>(r)] = static_cast<double>(cycleCounter.Read() - startCycles) / samples;
				instructions[static_cast<size_t>(r)] =
					static_cast<double>(instructionCounter.Read() - startInstructions) / samples;
				if (mode == modules::RadioMode::Wfm && !chain.IsStereo())
					std::printf("radio %d isn't in stereo\n", r);
			});
		}
		threads.clear();
		const double c = harness::Quantile(cycles, 0.5);
		const double n = harness::Quantile(instructions, 0.5);
		std::printf("%-6s %14.3f %14.3f %8.2f %11.2f\n", std::string(modules::ModeName(mode)).c_str(), c, n, n / c,
			100 * c * sampleRate / 3.6e9);
	}
}
