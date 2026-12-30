// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RecordingText.hpp"
#include "support/Test.hpp"

#include <limits>

using namespace modules;

TEST(RecordingTimeHasHoursOnlyWhenItNeedsThem)
{
	CHECK_EQUAL(RecordingTimeText(0), "00:00");
	CHECK_EQUAL(RecordingTimeText(59.99), "00:59");
	CHECK_EQUAL(RecordingTimeText(221.7), "03:41");
	CHECK_EQUAL(RecordingTimeText(3599), "59:59");
	CHECK_EQUAL(RecordingTimeText(3600), "1:00:00");
	CHECK_EQUAL(RecordingTimeText(36000 + 62), "10:01:02");
}

TEST(ByteCountsHaveOneDigitWhereItSaysSomething)
{
	CHECK_EQUAL(ByteCountText(0), "0 B");
	CHECK_EQUAL(ByteCountText(999), "999 B");
	CHECK_EQUAL(ByteCountText(1500), "1.5 kB");
	CHECK_EQUAL(ByteCountText(38'400'000), "38.4 MB");
	CHECK_EQUAL(ByteCountText(512'000'000), "512 MB");
	CHECK_EQUAL(ByteCountText(999'600'000), "1.0 GB");
	CHECK_EQUAL(ByteCountText(4'400'000'000), "4.4 GB");
	CHECK_EQUAL(ByteCountText(2'000'000'000'000'000), "2000 TB");
}

TEST(ShortByteCountsHaveThreeDigitsAtMost)
{
	CHECK_EQUAL(ShortByteCountText(0), "0 B");
	CHECK_EQUAL(ShortByteCountText(999), "999 B");
	CHECK_EQUAL(ShortByteCountText(6'937'600), "6.9 MB");
	CHECK_EQUAL(ShortByteCountText(9'949'999), "9.9 MB");
	CHECK_EQUAL(ShortByteCountText(9'990'000), "10 MB");
	CHECK_EQUAL(ShortByteCountText(36'676'608), "37 MB");
	CHECK_EQUAL(ShortByteCountText(999'600'000), "1.0 GB");
}

TEST(TimeLeftIsShortUntilItMatters)
{
	CHECK_EQUAL(TimeLeftText(0), "under 1 min left");
	CHECK_EQUAL(TimeLeftText(59), "under 1 min left");
	CHECK_EQUAL(TimeLeftText(51 * 60 + 30), "51 min left");
	CHECK_EQUAL(TimeLeftText(3 * 3600 + 20 * 60), "3 h 20 min left");
	CHECK_EQUAL(TimeLeftText(400 * 3600), "over 100 h left");
	CHECK_EQUAL(TimeLeftText(std::numeric_limits<double>::infinity()), "over 100 h left");
}
