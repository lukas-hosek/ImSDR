// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/Test.hpp"
#include "ui/FramePacer.hpp"

#include <vector>

using Clock = ui::FramePacer::Clock;

constexpr float kRefreshRate = 60;

// The time of this many refreshes after the start, or between them
static Clock::time_point AtRefresh(double refreshes)
{
	return Clock::time_point() +
		std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(refreshes / kRefreshRate));
}

static double InRefreshes(Clock::duration duration)
{
	return std::chrono::duration<double>(duration).count() * kRefreshRate;
}

TEST(FramePacerDrawsEveryRefreshWithVsync)
{
	ui::FramePacer pacer;
	for (int refresh = 0; refresh < 10; ++refresh)
		CHECK(pacer.IsTimeToDraw(AtRefresh(refresh), kRefreshRate, 1));
}

TEST(FramePacerWaitsWholeRefreshes)
{
	ui::FramePacer pacer;
	std::vector<int> drawn;
	for (int refresh = 0; refresh <= 12; ++refresh)
	{
		if (pacer.IsTimeToDraw(AtRefresh(refresh), kRefreshRate, 4))
			drawn.push_back(refresh);
	}
	CHECK((drawn == std::vector{0, 4, 8, 12}));
	// In between, the loop turns about once per refresh, and wakes half a refresh before the next frame
	CHECK_NEAR(InRefreshes(pacer.TimeToWait(AtRefresh(13), kRefreshRate)), 1.0, 1e-6);
	CHECK_NEAR(InRefreshes(pacer.TimeToWait(AtRefresh(15), kRefreshRate)), 0.5, 1e-6);
	CHECK_NEAR(InRefreshes(pacer.TimeToWait(AtRefresh(16), kRefreshRate)), 0.0, 1e-6);
	// A turn that comes a little early still draws: the frame waits for the next refresh anyway
	CHECK(!pacer.IsTimeToDraw(AtRefresh(15.4), kRefreshRate, 4));
	CHECK(pacer.IsTimeToDraw(AtRefresh(15.6), kRefreshRate, 4));
	// Back to vsync, it draws with the next refresh
	CHECK(pacer.IsTimeToDraw(AtRefresh(16.6), kRefreshRate, 1));
}

// Without a monitor, nothing holds the loop up as it presents a frame
TEST(FramePacerSlowsTheLoopDownWithoutVsync)
{
	ui::FramePacer pacer;
	int drawn = 0;
	int turns = 0;
	for (Clock::time_point now = AtRefresh(0); now < AtRefresh(100); ++turns)
	{
		if (pacer.IsTimeToDraw(now, kRefreshRate, 1))
		{
			++drawn;
			now += std::chrono::microseconds(100);
		}
		else
			now += pacer.TimeToWait(now, kRefreshRate);
	}
	CHECK(drawn >= 100);
	// The first one is at the start
	CHECK(drawn <= 201);
	CHECK(turns <= 402);
}
