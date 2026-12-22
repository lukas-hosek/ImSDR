// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrLossMeter.hpp"
#include "modules/sources/rtlsdr/RtlSdrSettings.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <random>
#include <vector>

using modules::RtlSdrLossMeter;

// Something that keeps the program from taking transfers for a while
struct LossMeterStall
{
	double begin = 0; // seconds
	double length = 0;
	double lost = 0; // what the transfers couldn't hold of it
};

struct FoundLoss
{
	double time = 0; // seconds
	double length = 0;
};

// When transfers arrive, and what the meter makes of it. The times are in seconds.
struct LossMeterSimulation
{
	std::vector<FoundLoss> Run(double length, const std::vector<LossMeterStall>& stalls)
	{
		RtlSdrLossMeter meter(sampleRate);
		std::minstd_rand random(1);
		std::exponential_distribution<double> usualDelay(1 / 100e-6);
		std::uniform_real_distribution<double> rareDelay(0, 20e-3);
		std::uniform_int_distribution<int> isDelayRare(0, 99);

		std::vector<FoundLoss> found;
		const double transferTime = kSamples / (sampleRate * (1 + clockError));
		double lost = 0;
		double arrival = 0;
		auto stall = stalls.begin();
		for (int64_t number = 1; arrival < length; ++number)
		{
			const double sent = static_cast<double>(number) * transferTime + lost;
			const double delay = usualDelay(random) + (isDelayRare(random) == 0 ? rareDelay(random) : 0);
			arrival = std::max(arrival + 20e-6, sent + delay);
			if (stall != stalls.end() && arrival >= stall->begin)
			{
				arrival = std::max(arrival, stall->begin + stall->length);
				lost += stall->lost;
				++stall;
			}
			const std::chrono::duration<double> sinceBegin(arrival);
			const uint64_t lostSamples = meter.Add(RtlSdrLossMeter::TimePoint() +
				std::chrono::duration_cast<std::chrono::steady_clock::duration>(sinceBegin), kSamples);
			if (lostSamples > 0)
				found.push_back({arrival, static_cast<double>(lostSamples) / sampleRate});
		}
		return found;
	}

	static constexpr int kSamples = 16'384;

	double sampleRate = 2.4e6;
	double clockError = 0; // a share of the rate
};

TEST(RtlSdrLossMeterHasNoFalseAlarms)
{
	for (const double sampleRate : modules::kRtlSdrSampleRates)
	{
		for (const double clockError : {-100e-6, 100e-6})
			CHECK((LossMeterSimulation{sampleRate, clockError}.Run(3600, {}).empty()));
		// The transfers hold all of it
		CHECK((LossMeterSimulation{sampleRate}.Run(20, {{3, 0.1}, {6, 0.3}, {6.4, 0.3}, {10, 0.3}}).empty()));
	}
}

TEST(RtlSdrLossMeterFindsWhatWasLost)
{
	for (const double sampleRate : modules::kRtlSdrSampleRates)
	{
		for (const double lost : {1.5e-3, 5e-3, 40e-3, 0.3, 2.0})
		{
			for (const double clockError : {-100e-6, 0.0, 100e-6})
			{
				const std::vector<FoundLoss> found = LossMeterSimulation{sampleRate, clockError}.Run(
					30, {{5, 0.4 + lost, lost}, {20, 0.4 + lost, lost}});
				CHECK_EQUAL(found.size(), 2u);
				for (size_t i = 0; i < found.size(); ++i)
				{
					// The delays on the way of 0.1 ms, and what the clocks drift apart until the loss is certain
					CHECK_NEAR(found[i].length, lost, 0.25e-3);
					const double end = (i == 0 ? 5 : 20) + 0.4 + lost;
					CHECK(found[i].time > end && found[i].time < end + 1.2);
				}
			}
		}
	}
}

TEST(RtlSdrLossMeterKeepsTwoLossesInARowApart)
{
	const std::vector<FoundLoss> found = LossMeterSimulation().Run(12, {{5, 0.5, 60e-3}, {5.8, 0.6, 160e-3}});
	double total = 0;
	for (const FoundLoss& loss : found)
		total += loss.length;
	CHECK_EQUAL(found.size(), 2u);
	CHECK_NEAR(total, 220e-3, 0.5e-3);
}
