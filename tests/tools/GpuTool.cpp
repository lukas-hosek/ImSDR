// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs one routine of the GPU over the samples on stdin, see Tool.hpp. Vulkan's validation layer watches all of them.

#include "gpu/Constellation.hpp"
#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/SpectrumAnalyzer.hpp"
#include "gpu/Waterfall.hpp"
#include "support/ImageReader.hpp"
#include "tools/Tool.hpp"

#include <chrono>
#include <complex>
#include <numeric>
#include <string>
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

// Writes the power of all lines, one after another. count is the number of lines to expect. With retune=1, every block
// has another centre frequency.
static void Spectrum(const Arguments& arguments)
{
	const gpu::Instance instance({}, true);
	const gpu::Device device(instance);
	gpu::SpectrumAnalyzer analyzer(device, {
		.size = arguments.Integer("size"),
		.window = static_cast<dsp::WindowFunction>(arguments.Integer("window")),
		.lineRate = arguments.Integer("line_rate"),
	});
	gpu::SpectrumRange range{.centerFrequency = 100e6, .sampleRate = arguments.Number("rate")};
	const double retuneStep = arguments.Integer("retune") * 1000.0;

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
		range.centerFrequency += retuneStep;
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

// Draws the waterfall of all lines. Each starts with three doubles: centre frequency, sample rate and size. Colour n
// gets the value n. With draw_each=1, the picture is drawn after every line, so that only its new rows are.
static void Waterfall(const Arguments& arguments)
{
	const gpu::Instance instance({}, true);
	const gpu::Device device(instance);
	gpu::WaterfallView view{
		.width = static_cast<uint32_t>(arguments.Integer("width")),
		.height = static_cast<uint32_t>(arguments.Integer("height")),
		.lowestFrequency = arguments.Number("lowest"),
		.highestFrequency = arguments.Number("highest"),
		.minDb = static_cast<float>(arguments.Number("min_db")),
		.maxDb = static_cast<float>(arguments.Number("max_db")),
		.background = 0xffffffff,
	};
	std::iota(view.colors.begin(), view.colors.end(), 0u);
	const gpu::Image image(device, {view.width + 100, view.height + 10});
	const gpu::Image smallImage(device, {2, 2});

	gpu::Waterfall waterfall(device);
	waterfall.SetLinesPerRow(arguments.Integer("lines_per_row"));
	const bool drawEach = arguments.Integer("draw_each") != 0;
	for (auto header = ReadBlock<double>(3); !header.empty(); header = ReadBlock<double>(3))
	{
		const gpu::SpectrumLine line{
			.range = {.centerFrequency = header[0], .sampleRate = header[1]},
			.power = ReadBlock<float>(static_cast<size_t>(header[2])),
		};
		waterfall.AddLine(line);
		// A small picture of the first lines must not leave anything behind
		if (waterfall.Version() == 2)
		{
			gpu::WaterfallView smallView = view;
			smallView.width = smallView.height = 2;
			waterfall.Draw(smallView, smallImage);
		}
		if (drawEach)
			waterfall.Draw(view, image);
	}
	waterfall.Draw(view, image);
	WriteBlock<uint32_t>(tests::ReadImage(device, image, {view.width, view.height}));
}

// Draws all batches of symbols, as many of them as the constellation keeps. Each starts with the number of its symbols,
// 32 bits long, or with -1 to clear the constellation.
static void Constellation(const Arguments& arguments)
{
	const gpu::Instance instance({}, true);
	const gpu::Device device(instance);
	gpu::ConstellationView view{
		.size = static_cast<uint32_t>(arguments.Integer("size")),
		.reach = static_cast<float>(arguments.Number("reach")),
		.dotSize = static_cast<float>(arguments.Number("dot_size")),
		.color = static_cast<uint32_t>(arguments.Number("color")),
	};
	for (size_t age = 0; age < view.opacities.size(); ++age)
		view.opacities[age] = static_cast<float>(arguments.Number("opacity" + std::to_string(age)));
	const gpu::Image image(device, {view.size + 100, view.size + 10});
	const gpu::Image smallImage(device, {5, 5});
	gpu::ConstellationView smallView = view;
	smallView.size = 5;

	gpu::Constellation constellation(device);
	const bool drawEach = arguments.Integer("draw_each") != 0;
	for (auto count = ReadBlock<int32_t>(1); !count.empty(); count = ReadBlock<int32_t>(1))
	{
		if (count[0] < 0)
			constellation.Clear();
		else
			constellation.AddBatch(ReadBlock<std::complex<int16_t>>(static_cast<size_t>(count[0])));
		// Earlier pictures of any size must not leave anything behind
		if (drawEach)
		{
			constellation.Draw(smallView, smallImage);
			constellation.Draw(view, image);
		}
	}
	constellation.Draw(view, image);
	WriteBlock<uint32_t>(tests::ReadImage(device, image, {view.size, view.size}));
}

static const Routines kRoutines = {
	{"constellation", Constellation},
	{"name", PrintName},
	{"spectrum", Spectrum},
	{"waterfall", Waterfall},
};

} // namespace tools

int main(int argc, char** argv) { return tools::RunRoutine(tools::kRoutines, std::span(argv, argv + argc)); }
