// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Each step of the channel on its own, with samples that are already in the L1 cache
#include "ChannelVariants.hpp"
#include "Harness.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/HalfbandDecimator.hpp"

#include <memory>

using harness::Complex;

int main()
{
	for (const size_t piece : {size_t{256}, size_t{512}, size_t{1024}})
	{
		base::AlignedBuffer<Complex> input(piece);
		base::AlignedBuffer<Complex> output(piece + 64);
		std::minstd_rand random(1);
		std::normal_distribution<float> normal;
		for (Complex& sample : input.Span())
			sample = {normal(random), normal(random)};
		constexpr int kTimes = 200;
		std::vector<harness::Variant> list;
		const auto add = [&](const char* name, auto process)
		{
			list.push_back({name, [&, process] { for (int i = 0; i < kTimes; ++i) process(); }});
		};
		const auto shifter = std::make_shared<dsp::FrequencyShifter>(10e6);
		shifter->SetShift(-5e5);
		add("shift, baseline", [&, shifter] { shifter->Process(input.Span(), output.Data()); });
		const auto fast = std::make_shared<variants::FastShifter>(10e6);
		fast->SetShift(-5e5);
		add("shift, parts apart", [&, fast] { fast->Process(input.Span(), output.Data()); });
		const auto half = std::make_shared<dsp::HalfbandDecimator>(0.014, piece);
		add("half-band 4, baseline", [&, half] { half->Process(input.Span(), output.Data()); });
		const auto wide = std::make_shared<variants::WideHalfband<4>>(0.014, piece);
		add("half-band 4, 4 vectors", [&, wide] { wide->Process(input.Span(), output.Data()); });
		const auto half28 = std::make_shared<dsp::HalfbandDecimator>(0.225, piece);
		add("half-band 28, baseline", [&, half28] { half28->Process(input.Span(), output.Data()); });
		const auto wide28 = std::make_shared<variants::WideHalfband<4>>(0.225, piece);
		add("half-band 28, 4 vectors", [&, wide28] { wide28->Process(input.Span(), output.Data()); });
		const auto fir8 = std::make_shared<variants::FirDecimator<8>>(0.014, piece);
		add("by 8 at once, 60 coefficients", [&, fir8] { fir8->Process(input.Span(), output.Data()); });
		const auto fir16 = std::make_shared<variants::FirDecimator<16>>(0.014, piece);
		add("by 16 at once, 160 coefficients", [&, fir16] { fir16->Process(input.Span(), output.Data()); });
		const auto shifting = std::make_shared<variants::ShiftingDecimator<8, 4>>(10e6, 140'000);
		shifting->SetShift(-5e5);
		add("by 8 with the shift, 60", [&, shifting] { shifting->Process(input.Span(), output.Data()); });
		const auto turned = std::make_shared<variants::TurnedDecimator<8>>(10e6, 140'000);
		turned->SetShift(-5e5);
		add("E by 8 with the shift, turned later", [&, turned] { turned->Process(input.Span(), output.Data()); });
		const std::string title = "L1, pieces of " + std::to_string(piece);
		harness::Compare(title.c_str(), list, static_cast<double>(piece) * kTimes, 10e6, 60);
	}
}
