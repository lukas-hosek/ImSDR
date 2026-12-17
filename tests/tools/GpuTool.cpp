// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs one routine of the GPU over the samples on stdin, see Tool.hpp. Vulkan's validation layer watches all of them.

#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/SpectrumAnalyzer.hpp"
#include "tools/Tool.hpp"

#include <chrono>
#include <thread>

namespace tools
{

// The name of the GPU, which tells the driver
static void PrintName(const Arguments&)
{
	const gpu::Instance instance({}, false);
	const gpu::Device device(instance);
	WriteBlock<char>(device.Name());
}

// Writes the power of all lines, one after another. count is the number of lines to expect.
static void Spectrum(const Arguments& arguments)
{
	const gpu::Instance instance({}, true);
	const gpu::Device device(instance);
	gpu::SpectrumAnalyzer analyzer(device, {
		.size = arguments.Integer("size"),
		.window = static_cast<dsp::WindowFunction>(arguments.Integer("window")),
		.lineRate = arguments.Integer("line_rate"),
	});
	const gpu::SpectrumRange range{.centerFrequency = 100e6, .sampleRate = arguments.Number("rate")};

	int missing = arguments.Integer("count");
	gpu::SpectrumLine line;
	const auto writeLines = [&]
	{
		while (analyzer.ReadLine(line))
		{
			WriteBlock<float>(line.power);
			--missing;
		}
	};
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		while (!samples.empty())
		{
			samples = samples.subspan(analyzer.Process(samples, range));
			writeLines();
		}
	});
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (missing > 0)
	{
		if (std::chrono::steady_clock::now() > deadline)
			throw std::runtime_error("lines are missing");
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		writeLines();
	}
}

static const Routines kRoutines = {
	{"name", PrintName},
	{"spectrum", Spectrum},
};

} // namespace tools

int main(int argc, char** argv) { return tools::RunRoutine(tools::kRoutines, std::span(argv, argv + argc)); }
