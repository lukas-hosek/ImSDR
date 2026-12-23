// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Resamplers with the rates that the radio has. Errors are against the same filter in double precision.
#include "Harness.hpp"
#include "ResamplerVariants.hpp"
#include "dsp/Resampler.hpp"

#include <functional>
#include <memory>

using harness::Complex;

struct Case
{
	const char* name;
	double inputRate;
	double outputRate;
	double passband;
	size_t piece;
};

int main()
{
	for (const Case& c : {Case{"WFM at 10 MS/s: 312.5 to 384 kHz", 312'500, 384'000, 140'000, 128},
			 Case{"NFM at 10 MS/s: 78.125 to 48 kHz", 78'125, 48'000, 20'000, 32},
			 Case{"RDS: 6 to 19 kHz", 6'000, 19'000, 2'400, 32},
			 Case{"Slice: 10 to 8 MHz", 10e6, 8e6, 3.6e6, 2048}})
	{
		constexpr size_t kPieces = 100;
		std::vector<Complex> input(kPieces * c.piece);
		std::minstd_rand random(1);
		std::normal_distribution<float> normal(0, 0.1f);
		for (Complex& sample : input)
			sample = {normal(random), normal(random)};

		using Process = std::function<int(std::span<const Complex>, Complex*)>;
		std::vector<std::pair<std::string, Process>> resamplers;
		const auto add = [&]<class Resampler>(const char* name, std::shared_ptr<Resampler> resampler)
		{
			resamplers.push_back({name,
				[=](std::span<const Complex> in, Complex* out) { return resampler->Process(in, out); }});
		};
		add("A baseline", std::make_shared<dsp::Resampler>(c.inputRate, c.outputRate, c.passband, c.piece));
		add("B twice as many sums", std::make_shared<variants::ResamplerFrame<variants::TwoSumsKernel>>(
			c.inputRate, c.outputRate, c.passband, c.piece));
		add("C interpolates first, 2 sums",
			std::make_shared<variants::ResamplerFrame<variants::InterpolateFirstKernel<2>>>(
				c.inputRate, c.outputRate, c.passband, c.piece));
		add("C interpolates first, 4 sums",
			std::make_shared<variants::ResamplerFrame<variants::InterpolateFirstKernel<4>>>(
				c.inputRate, c.outputRate, c.passband, c.piece));
		add("D real and imaginary parts apart",
			std::make_shared<variants::SplitResampler>(c.inputRate, c.outputRate, c.passband, c.piece));
		add("E D without a table of differences", std::make_shared<variants::SmallTableResampler<false, false>>(
			c.inputRate, c.outputRate, c.passband, c.piece));
		add("F E with an integer position", std::make_shared<variants::SmallTableResampler<true, false>>(
			c.inputRate, c.outputRate, c.passband, c.piece));
		add("F with one pair of sums", std::make_shared<variants::SmallTableResampler<true, false, false>>(
			c.inputRate, c.outputRate, c.passband, c.piece));
		add("G F, fetching ahead", std::make_shared<variants::SmallTableResampler<true, true>>(
			c.inputRate, c.outputRate, c.passband, c.piece));
		add("H F, sums of four at once", std::make_shared<variants::BatchResampler<false>>(
			c.inputRate, c.outputRate, c.passband, c.piece));
		add("H with a table of differences", std::make_shared<variants::BatchResampler<true>>(
			c.inputRate, c.outputRate, c.passband, c.piece));

		const variants::ResamplerDesign design(c.inputRate, c.outputRate, c.passband, 4);
		std::printf("%s, %zu coefficients\n", c.name, design.length);
		std::vector<Complex> output(static_cast<size_t>(
			static_cast<double>(input.size() + 100) * c.outputRate / c.inputRate) + 100);
		const auto runAll = [&](const Process& process)
		{
			size_t count = 0;
			for (size_t i = 0; i < input.size(); i += c.piece)
				count += static_cast<size_t>(process(std::span(input).subspan(i, c.piece), &output[count]));
			return count;
		};
		size_t outputs = 0;
		for (const auto& [name, process] : resamplers)
		{
			// Zeros at the end of a longer filter need samples that are still to come, so it lags behind by a few
			const size_t count = runAll(process);
			outputs = std::max(outputs, count);
			double best = 1e9;
			for (size_t extra = 0; extra <= 4; extra += 4)
			{
				double error = 0;
				double power = 0;
				for (size_t n = 200; n + 200 < count; ++n)
				{
					const double position =
						static_cast<double>(n) * c.inputRate / c.outputRate - static_cast<double>(design.length + extra - 1);
					const double whole = std::floor(position);
					const double filterPosition = (position - whole) * variants::kFilterCount;
					const auto index = static_cast<size_t>(filterPosition);
					const double weight = filterPosition - static_cast<double>(index);
					std::complex<double> exact;
					for (size_t k = 0; k < design.length; ++k)
					{
						const double coefficient = (1 - weight) * design.filters[index * design.length + k]
							+ weight * design.filters[(index + 1) * design.length + k];
						const auto place = static_cast<int64_t>(whole) + static_cast<int64_t>(k);
						if (place >= 0 && place < static_cast<int64_t>(input.size()))
							exact += coefficient * std::complex<double>(input[static_cast<size_t>(place)]);
					}
					error += std::norm(std::complex<double>(output[n]) - exact);
					power += std::norm(exact);
				}
				best = std::min(best, 10 * std::log10(error / power));
			}
			std::printf("  %-34s %zu results, error %.1f dB\n", name.c_str(), count, best);
		}
		std::vector<harness::Variant> list;
		for (const auto& [name, process] : resamplers)
			list.push_back({name, [&, process] { runAll(process); }});
		harness::Compare("per result", list, static_cast<double>(outputs), c.outputRate, 100);
	}
}
