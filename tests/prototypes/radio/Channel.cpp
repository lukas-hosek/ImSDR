// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Shift and decimation, first the steps on their own and then together, for the channels that the radio cuts out
#include "ChannelVariants.hpp"
#include "Harness.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/HalfbandDecimator.hpp"

#include <functional>
#include <memory>

using harness::Complex;
using Process = std::function<size_t(std::span<const Complex>, Complex*)>;

constexpr size_t kPiece = 4096;

static double MeasuredGainDb(const Process& process, double frequency, double rate, int factor)
{
	// The power that a tone leaves at the output
	std::vector<Complex> input(1 << 16);
	for (size_t i = 0; i < input.size(); ++i)
		input[i] = Complex(std::polar(1.0, 2 * std::numbers::pi * std::remainder(frequency / rate * static_cast<double>(i), 1.0)));
	std::vector<Complex> output(input.size() / static_cast<size_t>(factor) + 64);
	size_t count = 0;
	for (size_t i = 0; i < input.size(); i += 4096)
		count += process(std::span(input).subspan(i, 4096), &output[count]);
	double power = 0;
	for (size_t i = count / 2; i < count; ++i)
		power += std::norm(std::complex<double>(output[i]));
	return 10 * std::log10(power / static_cast<double>(count - count / 2) + 1e-20);
}

int main()
{
	const std::vector<Complex> band = harness::MakeBand(10e6);
	const std::span<const Complex> input = std::span(band).first(244 * kPiece); // 8 MB, from the L3 cache
	constexpr double kRate = 10e6;
	const double shift = -500'000;

	const auto measure = [&](const char* title, std::vector<std::pair<std::string, Process>> list, size_t piece = kPiece)
	{
		std::vector<harness::Variant> variants;
		static std::vector<Complex> output(1 << 16);
		for (const auto& [name, process] : list)
			variants.push_back({name, [&, process]
			{
				for (size_t i = 0; i < input.size(); i += piece)
					process(input.subspan(i, piece), output.data());
			}});
		harness::Compare(title, variants, static_cast<double>(input.size()), kRate, 30);
	};

	// Alone
	{
		const auto baseline = std::make_shared<dsp::FrequencyShifter>(kRate);
		baseline->SetShift(shift);
		const auto fast = std::make_shared<variants::FastShifter>(kRate);
		fast->SetShift(shift);
		measure("Shift", {{"A baseline",
			[=](auto in, Complex* out) { baseline->Process(in, out); return in.size(); }},
			{"B parts of the rotations apart",
			[=](auto in, Complex* out) { fast->Process(in, out); return in.size(); }}});
	}
	for (const double passband : {0.45 / 32, 0.45 / 2})
	{
		std::vector<std::pair<std::string, Process>> list;
		const auto baseline = std::make_shared<dsp::HalfbandDecimator>(passband, kPiece);
		list.push_back({"A baseline", [=](auto in, Complex* out)
			{ return static_cast<size_t>(baseline->Process(in, out)); }});
		const auto add = [&]<class Halfband>(const char* name, std::shared_ptr<Halfband> halfband)
		{
			list.push_back({name, [=](auto in, Complex* out) { return halfband->Process(in, out); }});
		};
		const auto narrow = std::make_shared<variants::WideHalfband<2>>(passband, kPiece);
		add("B 2 vectors at once", narrow);
		add("B 3 vectors at once", std::make_shared<variants::WideHalfband<3>>(passband, kPiece));
		add("B 4 vectors at once", std::make_shared<variants::WideHalfband<4>>(passband, kPiece));
		add("B 6 vectors at once", std::make_shared<variants::WideHalfband<6>>(passband, kPiece));
		add("B 8 vectors at once", std::make_shared<variants::WideHalfband<8>>(passband, kPiece));
		std::printf("Pieces of 4096 and of 1024:\n");
		const std::string title =
			"Half-band stage with " + std::to_string(narrow->CoefficientCount()) + " coefficients";
		measure(title.c_str(), list);
		measure(title.c_str(), list, 1024);
	}

	// Together, from the input to a sixteenth or a thirty-second of its rate
	for (const size_t piece : {size_t{4096}, size_t{1024}, size_t{512}})
	{
		std::vector<std::pair<std::string, Process>> list;
		{
			const auto shifter = std::make_shared<dsp::FrequencyShifter>(kRate);
			shifter->SetShift(shift);
			const auto cascade = std::make_shared<dsp::HalfbandCascade>(32, 4096);
			const auto work = std::make_shared<base::AlignedBuffer<Complex>>(size_t{4096});
			list.push_back({"A baseline, by 32", [=](auto in, Complex* out)
			{
				shifter->Process(in, work->Data());
				return static_cast<size_t>(cascade->Process(work->Span().first(in.size()), out));
			}});
		}
		{
			const auto shifter = std::make_shared<variants::FastShifter>(kRate);
			shifter->SetShift(shift);
			const auto stages = std::make_shared<std::vector<variants::WideHalfband<4>>>();
			for (const int remaining : {32, 16, 8, 4, 2})
				stages->emplace_back(0.45 / remaining, 4096);
			const auto work = std::make_shared<base::AlignedBuffer<Complex>>(size_t{4096});
			list.push_back({"B both faster, by 32", [=](auto in, Complex* out)
			{
				shifter->Process(in, work->Data());
				size_t count = in.size();
				for (auto& stage : *stages)
					count = stage.Process(work->Span().first(count), work->Data());
				std::copy_n(work->Data(), count, out);
				return count;
			}});
			const auto first = std::make_shared<std::vector<variants::WideHalfband<4>>>();
			for (const double protect : {0.014, 0.028, 0.056, 0.112})
				first->emplace_back(protect, 4096);
			const auto shifter2 = std::make_shared<variants::FastShifter>(kRate);
			shifter2->SetShift(shift);
			const auto work2 = std::make_shared<base::AlignedBuffer<Complex>>(size_t{4096});
			list.push_back({"B without the last stage, by 16", [=](auto in, Complex* out)
			{
				shifter2->Process(in, work2->Data());
				size_t count = in.size();
				for (auto& stage : *first)
					count = stage.Process(work2->Span().first(count), work2->Data());
				std::copy_n(work2->Data(), count, out);
				return count;
			}});
		}
		const auto addFir = [&]<size_t kFactor>(
								const char* name, std::integral_constant<size_t, kFactor>, bool hasFreeGaps = false)
		{
			const auto shifter = std::make_shared<variants::FastShifter>(kRate);
			shifter->SetShift(shift);
			const auto fir = std::make_shared<variants::FirDecimator<kFactor>>(0.014, 4096, hasFreeGaps);
			const auto stages = std::make_shared<std::vector<variants::WideHalfband<4>>>();
			for (size_t remaining = 16 / kFactor; remaining > 1; remaining /= 2)
				stages->emplace_back(0.014 * 16 / static_cast<double>(remaining), 4096);
			const auto work = std::make_shared<base::AlignedBuffer<Complex>>(size_t{4096});
			list.push_back({name + (", " + std::to_string(fir->Length())), [=](auto in, Complex* out)
			{
				shifter->Process(in, work->Data());
				size_t count = fir->Process(work->Span().first(in.size()), work->Data());
				for (auto& stage : *stages)
					count = stage.Process(work->Span().first(count), work->Data());
				std::copy_n(work->Data(), count, out);
				return count;
			}});
		};
		addFir("C first by 4 at once", std::integral_constant<size_t, 4>());
		addFir("C first by 8 at once", std::integral_constant<size_t, 8>());
		addFir("C by 16 at once", std::integral_constant<size_t, 16>());
		addFir("F C by 4 with free gaps", std::integral_constant<size_t, 4>(), true);
		addFir("F C by 8 with free gaps", std::integral_constant<size_t, 8>(), true);
		addFir("F C by 16 with free gaps", std::integral_constant<size_t, 16>(), true);
		const auto addShifting = [&]<size_t kFactor, size_t kResults>(
									 const char* name, std::integer_sequence<size_t, kFactor, kResults>)
		{
			const auto fir = std::make_shared<variants::ShiftingDecimator<kFactor, kResults>>(kRate, 140'000);
			fir->SetShift(shift);
			const auto stages = std::make_shared<std::vector<variants::WideHalfband<4>>>();
			for (size_t remaining = 16 / kFactor; remaining > 1; remaining /= 2)
				stages->emplace_back(0.014 * 16 / static_cast<double>(remaining), 4096);
			const auto work = std::make_shared<base::AlignedBuffer<Complex>>(size_t{4096});
			list.push_back({name + (", " + std::to_string(fir->Length())), [=](auto in, Complex* out)
			{
				size_t count = fir->Process(in, work->Data());
				for (auto& stage : *stages)
					count = stage.Process(work->Span().first(count), work->Data());
				std::copy_n(work->Data(), count, out);
				return count;
			}});
		};
		addShifting("D shift in the filter by 8, 4 results", std::integer_sequence<size_t, 8, 4>());

		const auto addTurned = [&]<size_t kFactor>(
								   const char* name, std::integral_constant<size_t, kFactor>, bool hasFreeGaps = false)
		{
			const auto fir = std::make_shared<variants::TurnedDecimator<kFactor>>(kRate, 140'000, hasFreeGaps);
			fir->SetShift(shift);
			const auto stages = std::make_shared<std::vector<variants::WideHalfband<4>>>();
			for (size_t remaining = 16 / kFactor; remaining > 1; remaining /= 2)
				stages->emplace_back(0.014 * 16 / static_cast<double>(remaining), 4096);
			const auto work = std::make_shared<base::AlignedBuffer<Complex>>(size_t{4096});
			list.push_back({name + (", " + std::to_string(fir->Length())), [=](auto in, Complex* out)
			{
				size_t count = fir->Process(in, work->Data());
				for (auto& stage : *stages)
					count = stage.Process(work->Span().first(count), work->Data());
				std::copy_n(work->Data(), count, out);
				return count;
			}});
		};
		addTurned("E shift in the filter, by 4 first", std::integral_constant<size_t, 4>());
		addTurned("E shift in the filter, by 8 first", std::integral_constant<size_t, 8>());
		addTurned("E shift in the filter, by 16", std::integral_constant<size_t, 16>());
		addTurned("G E by 4 with free gaps", std::integral_constant<size_t, 4>(), true);
		addTurned("G E by 8 with free gaps", std::integral_constant<size_t, 8>(), true);
		addTurned("G E by 16 with free gaps", std::integral_constant<size_t, 16>(), true);

		if (piece == 4096)
		{
			std::printf("Level of tones, in dB: in the channel's middle, at its edge, and what is folded onto the edge\n");
			for (const auto& [name, process] : list)
			{
				const int factor = name.find("by 32") != std::string::npos ? 32 : 16;
				const double outputRate = kRate / factor;
				std::printf("%-46s", name.c_str());
				for (const double offset : {0.0, 139'000.0, -139'000.0, outputRate - 139'000, -outputRate + 139'000,
						 kRate / 8 - 139'000, kRate / 8 + 139'000, -kRate / 4 + 139'000, kRate / 2 - 139'000})
					std::printf(" %7.2f", MeasuredGainDb(process, 500'000 + offset, kRate, factor));
				std::printf("\n");
			}
		}
		const std::string title = "Shift and decimation, pieces of " + std::to_string(piece);
		measure(title.c_str(), list, piece);
	}
}
