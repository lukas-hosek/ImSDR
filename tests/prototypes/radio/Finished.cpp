// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// The finished blocks of dsp/ against the prototypes that they come from
#include "ChannelVariants.hpp"
#include "FirVariants.hpp"
#include "Harness.hpp"
#include "ResamplerVariants.hpp"
#include "dsp/Decimator.hpp"
#include "dsp/Fft.hpp"
#include "dsp/FirFilter.hpp"
#include "dsp/Resampler.hpp"

#include <memory>

using harness::Complex;

int main()
{
	harness::Pin(0);
	constexpr size_t kPiece = 4096;
	const std::vector<Complex> band = harness::MakeBand(10e6);
	const std::span<const Complex> input = std::span(band).first(244 * kPiece);
	std::vector<Complex> output(kPiece);
	std::vector<harness::Variant> list;
	const auto add = [&](std::string name, auto process)
	{
		list.push_back({std::move(name), [&, process]
		{
			for (size_t i = 0; i < input.size(); i += kPiece)
				process(input.subspan(i, kPiece));
		}});
	};
	const auto turned = std::make_shared<variants::TurnedDecimator<8>>(10e6, 140e3, true);
	turned->SetShift(-5e5);
	const auto halfband = std::make_shared<variants::WideHalfband<4>>(140e3 / 1.25e6, kPiece / 8 + 1);
	add("prototype by 16", [&, turned, halfband](std::span<const Complex> samples)
	{
		const size_t count = turned->Process(samples, output.data());
		halfband->Process(std::span<const Complex>(output).first(count), output.data());
	});
	for (const auto& [name, factor, passband] :
		{std::tuple("dsp::Decimator by 16, 140 kHz", 16, 140e3), std::tuple("dsp::Decimator by 128, 24 kHz", 128, 24e3)})
	{
		const auto decimator = std::make_shared<dsp::Decimator>(10e6, factor, passband);
		decimator->SetShift(-5e5);
		add(name, [&, decimator](std::span<const Complex> samples) { decimator->Process(samples, output.data()); });
	}
	const auto filter = std::make_shared<dsp::DecimationFilter>(8, 0.014, kPiece);
	filter->SetShift(-0.05);
	add("dsp::DecimationFilter by 8", [&, filter](std::span<const Complex> samples) { filter->Process(samples); });
	harness::Compare("Decimation, cycles per sample at 10 MS/s", list, static_cast<double>(input.size()), 10e6, 30);

	list.clear();
	const auto prototype = std::make_shared<variants::BatchResampler<true>>(625e3, 384e3, 140e3, kPiece);
	const auto resampler = std::make_shared<dsp::Resampler>(625e3, 384e3, 140e3, kPiece);
	std::vector<Complex> few(band.begin(), band.begin() + 256);
	const auto repeat = [&](auto process)
	{
		return [&, process]
		{
			for (int i = 0; i < 400; ++i)
				process();
		};
	};
	list.push_back({"prototype", repeat([&, prototype] { prototype->Process(few, output.data()); })});
	list.push_back({"dsp::Resampler", repeat([&, resampler] { resampler->Process(few, output.data()); })});
	harness::Compare("Resampler, cycles per result", list, 400 * 256 * 384.0 / 625, 384e3, 60);

	for (const size_t size : {256, 512, 1024})
	{
		list.clear();
		const auto old = std::make_shared<variants::StockhamFft>(size);
		const auto fft = std::make_shared<dsp::Fft>(size);
		std::vector<Complex> values(band.begin(), band.begin() + static_cast<std::ptrdiff_t>(size));
		const auto both = [&](auto transform)
		{
			return repeat([&, transform]
			{
				std::copy_n(band.begin(), size, values.begin());
				transform->Forward(values);
			});
		};
		list.push_back({"prototype", both(old)});
		list.push_back({"dsp::Fft", both(fft)});
		harness::Compare(("FFT of " + std::to_string(size)).c_str(), list, 400.0 * static_cast<double>(size), 48e3, 60);
	}

	for (const auto& [length, piece] : {std::pair<size_t, size_t>(69, 1920), {827, 240}, {2477, 240}})
	{
		list.clear();
		std::vector<std::complex<double>> response(length);
		for (size_t i = 0; i < length; ++i)
			response[i] = 1.0 / (2 + std::abs(static_cast<double>(i) - static_cast<double>(length / 2)));
		std::vector<Complex> coefficients(response.begin(), response.end());
		std::vector<Complex> values(band.begin(), band.begin() + static_cast<std::ptrdiff_t>(piece));
		const auto filter = std::make_shared<dsp::FirFilter>(length);
		filter->SetCoefficients(coefficients);
		const auto both = [&](auto process)
		{
			return [&, process]
			{
				for (int i = 0; i < 40; ++i)
				{
					std::copy_n(band.begin(), values.size(), values.begin());
					process->Process(values);
				}
			};
		};
		if (length < 100)
			list.push_back({"prototype", both(std::make_shared<variants::WrittenOutFir>(response, piece))});
		else
			list.push_back({"prototype", both(std::make_shared<variants::SpectralFir>(response, length < 1000 ? 128 : 256))});
		list.push_back({"dsp::FirFilter", both(filter)});
		harness::Compare(("Filter of " + std::to_string(length)).c_str(), list, 40.0 * static_cast<double>(piece), 48e3, 60);
	}
}
