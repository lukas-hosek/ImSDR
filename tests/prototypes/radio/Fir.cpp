// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Filters with the lengths and the pieces that the radio has. Errors are against a sum in double precision.
#include "FirVariants.hpp"
#include "Harness.hpp"
#include "dsp/FirFilter.hpp"

#include <functional>
#include <memory>

using harness::Complex;

struct Case
{
	const char* name;
	double rate;
	double transition;
	double low;
	double high;
	size_t piece;
};

// As dsp::BandFilter designs it, with a simpler window: the values don't matter here
static std::vector<std::complex<double>> Design(const Case& c)
{
	const size_t length = static_cast<size_t>(74.05 / (14.357 * c.transition / c.rate) + 2) | 1;
	std::vector<std::complex<double>> response(length);
	double sum = 0;
	for (size_t i = 0; i < length; ++i)
	{
		const double distance = static_cast<double>(i) - static_cast<double>(length / 2);
		const double x = std::numbers::pi * (c.high - c.low) / c.rate * distance;
		const double window = std::pow(std::cos(std::numbers::pi * distance / static_cast<double>(length + 1)), 2);
		const double value = (x == 0 ? 1 : std::sin(x) / x) * window;
		sum += value;
		response[i] = value * std::polar(1.0, std::numbers::pi * (c.high + c.low) / c.rate * distance);
	}
	for (auto& value : response)
		value /= sum;
	return response;
}

int main()
{
	for (const Case& c : {Case{"WFM, 200 kHz", 384'000, 30'000, -100'000, 100'000, 1920},
			 Case{"AM, 9 kHz", 48'000, 300, -4'500, 4'500, 240}, Case{"USB, 2.7 kHz", 48'000, 300, 300, 3'000, 240},
			 Case{"CW, 500 Hz", 48'000, 100, -250, 250, 240}, Case{"NFM audio", 48'000, 100, 300, 3'000, 240}})
	{
		const std::vector<std::complex<double>> response = Design(c);
		const size_t length = response.size();
		constexpr size_t kPieces = 4; // stays in the L2 cache, as the channel does
		std::vector<Complex> input(kPieces * c.piece);
		std::minstd_rand random(1);
		std::normal_distribution<float> normal(0, 0.1f);
		for (Complex& sample : input)
			sample = {normal(random), normal(random)};

		using Process = std::function<void(std::span<Complex>)>;
		std::vector<std::pair<std::string, Process>> filters;
		const auto baseline = std::make_shared<dsp::FirFilter>(length, static_cast<int>(c.piece));
		for (size_t i = 0; i < length; ++i)
			baseline->SetCoefficient(i, response[i]);
		filters.push_back({"A baseline", [=](std::span<Complex> s) { baseline->Process(s); }});
		const auto add = [&]<class Filter>(const char* name, std::shared_ptr<Filter> filter)
		{
			filters.push_back({name, [=](std::span<Complex> s) { filter->Process(s); }});
		};
		add("B 2 vectors, complex", std::make_shared<variants::DirectFir<2, false>>(response, c.piece));
		add("B 4 vectors, complex", std::make_shared<variants::DirectFir<4, false>>(response, c.piece));
		add("B 6 vectors, complex", std::make_shared<variants::DirectFir<6, false>>(response, c.piece));
		const bool isSymmetric = c.low == -c.high;
		if (isSymmetric)
		{
			add("C 4 vectors, real", std::make_shared<variants::DirectFir<4, true>>(response, c.piece));
			add("F D written out, 4 vectors", std::make_shared<variants::WrittenOutFir>(response, c.piece));
			add("G aligned, 4 vectors, 128", std::make_shared<variants::AlignedFir<128>>(response, c.piece));
			add("G aligned, 4 vectors, 256", std::make_shared<variants::AlignedFir<256>>(response, c.piece));
			add("G aligned, 8 vectors, 128", std::make_shared<variants::AlignedWideFir<128, 8>>(response, c.piece));
			add("G aligned, 8 vectors, 256", std::make_shared<variants::AlignedWideFir<256, 8>>(response, c.piece));
			add("G aligned, 10 vectors, 240", std::make_shared<variants::AlignedWideFir<240, 10>>(response, c.piece));
			add("G aligned, 12 vectors, 240", std::make_shared<variants::AlignedWideFir<240, 12>>(response, c.piece));
			add("C 8 vectors, real", std::make_shared<variants::DirectFir<8, true>>(response, c.piece));
			add("C 10 vectors, real", std::make_shared<variants::DirectFir<10, true>>(response, c.piece));
			add("C 12 vectors, real", std::make_shared<variants::DirectFir<12, true>>(response, c.piece));
			add("D 4 vectors, real, folded", std::make_shared<variants::FoldedFir<4>>(response, c.piece));
			add("D 6 vectors, real, folded", std::make_shared<variants::FoldedFir<6>>(response, c.piece));
		}
		add("E spectra of 128", std::make_shared<variants::SpectralFir>(response, 64));
		add("E spectra of 256", std::make_shared<variants::SpectralFir>(response, 128));
		add("E spectra of 512", std::make_shared<variants::SpectralFir>(response, 256));
		add("E spectra of 1024", std::make_shared<variants::SpectralFir>(response, 512));
		add("E spectra of 2048", std::make_shared<variants::SpectralFir>(response, 1024));

		// Correct first, in pieces of changing length
		std::printf("%s: %zu coefficients, pieces of %zu\n", c.name, length, c.piece);
		std::vector<std::complex<double>> exact(input.size());
		double power = 0;
		for (size_t i = 0; i < exact.size(); ++i)
		{
			for (size_t k = 0; k < std::min(length, i + 1); ++k)
				exact[i] += response[k] * std::complex<double>(input[i - k]);
			power += std::norm(exact[i]);
		}
		for (const auto& [name, process] : filters)
		{
			std::vector<Complex> output = input;
			size_t number = 0;
			for (size_t start = 0; start < output.size();)
			{
				const size_t count = std::min(output.size() - start, c.piece - number++ % 7);
				process(std::span(output).subspan(start, count));
				start += count;
			}
			double error = 0;
			double highest = 0;
			for (size_t i = 0; i < exact.size(); ++i)
			{
				const double off = std::norm(std::complex<double>(output[i]) - exact[i]);
				error += off;
				highest = std::max(highest, off);
			}
			std::printf("  %-28s error %.1f dB, at most %.1f dB\n", name.c_str(), 10 * std::log10(error / power),
				10 * std::log10(highest * static_cast<double>(exact.size()) / power));
		}

		std::vector<harness::Variant> list;
		std::vector<Complex> work(input.size());
		for (const auto& [name, process] : filters)
			list.push_back({name, [&, process]
			{
				std::ranges::copy(input, work.begin());
				for (size_t i = 0; i < kPieces; ++i)
					process(std::span(work).subspan(i * c.piece, c.piece));
			}});
		list.push_back({"(only the harness's copy)", [&] { std::ranges::copy(input, work.begin()); }});
		harness::Compare("per sample of the channel", list, static_cast<double>(input.size()), c.rate, 200);
	}
}
