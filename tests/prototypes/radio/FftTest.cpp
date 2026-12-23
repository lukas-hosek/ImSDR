// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Transforms against the baseline and FFTW, with their error against a transform in double precision
#include "FftVariants.hpp"
#include "Harness.hpp"
#include "dsp/Fft.hpp"

#include <fftw3.h>

#include <memory>

using harness::Complex;

static std::vector<std::complex<double>> Exact(const std::vector<Complex>& input, bool isInverse)
{
	const size_t n = input.size();
	std::vector<std::complex<double>> values(input.begin(), input.end());
	fftw_plan plan = fftw_plan_dft_1d(static_cast<int>(n), reinterpret_cast<fftw_complex*>(values.data()),
		reinterpret_cast<fftw_complex*>(values.data()), isInverse ? FFTW_BACKWARD : FFTW_FORWARD, FFTW_ESTIMATE);
	fftw_execute(plan);
	fftw_destroy_plan(plan);
	return values;
}

static double ErrorDb(std::span<const Complex> values, const std::vector<std::complex<double>>& exact, double scale)
{
	double error = 0;
	double power = 0;
	for (size_t i = 0; i < exact.size(); ++i)
	{
		error += std::norm(std::complex<double>(values[i]) * scale - exact[i]);
		power += std::norm(exact[i]);
	}
	return 10 * std::log10(error / power + 1e-30);
}

int main()
{
	for (const size_t size : {256u, 512u, 1024u, 2048u, 4096u})
	{
		std::minstd_rand random(1);
		std::normal_distribution<float> normal;
		std::vector<Complex> input(size);
		for (Complex& value : input)
			value = {normal(random), normal(random)};
		base::AlignedBuffer<Complex> work(size);
		base::AlignedBuffer<Complex> output(size);
		const dsp::Fft baseline(size);
		variants::StockhamFft stockham(size);
		fftwf_plan plan = fftwf_plan_dft_1d(static_cast<int>(size), reinterpret_cast<fftwf_complex*>(work.Data()),
			reinterpret_cast<fftwf_complex*>(output.Data()), FFTW_FORWARD, FFTW_MEASURE);
		constexpr int kTimes = 64;
		const auto repeat = [&](auto transform)
		{
			return [&, transform]
			{
				for (int i = 0; i < kTimes; ++i)
				{
					std::ranges::copy(input, work.Data());
					transform();
				}
			};
		};
		std::vector<harness::Variant> list = {
			{"baseline, radix 2", repeat([&] { baseline.Forward(work.Span()); })},
			{"Stockham, radix 4", repeat([&] { stockham.Forward(work.Span()); })},
			{"Stockham, radix 4, inverse", repeat([&] { stockham.Inverse(work.Span()); })},
			{"FFTW, measured plan", repeat([&] { fftwf_execute(plan); })},
			{"only the copy", repeat([&] {})},
		};
		const std::string title = "FFT of " + std::to_string(size) + ", cycles per value";
		harness::Compare(title.c_str(), list, static_cast<double>(size) * kTimes, 48'000, 200);
		std::ranges::copy(input, work.Data());
		baseline.Forward(work.Span());
		std::printf("error: baseline %.1f dB", ErrorDb(work.Span(), Exact(input, false), 1));
		std::ranges::copy(input, work.Data());
		stockham.Forward(work.Span());
		std::printf(", Stockham %.1f dB", ErrorDb(work.Span(), Exact(input, false), 1));
		std::ranges::copy(input, work.Data());
		stockham.Inverse(work.Span());
		std::printf(", inverse %.1f dB\n\n", ErrorDb(work.Span(), Exact(input, true), 1));
	}
}
