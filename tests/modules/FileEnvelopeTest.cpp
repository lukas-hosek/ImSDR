// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/FileEnvelope.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>

using namespace std::chrono_literals;
using modules::FileEnvelope;

// ci16 samples with only I: at first of this amplitude, from the middle on of the other
static std::filesystem::path WriteSteps(
	const test::TemporaryFolder& folder, const std::string& name, int16_t first, int16_t second)
{
	constexpr int kSamples = 200'000;
	std::string data;
	for (int i = 0; i < kSamples; ++i)
	{
		const int16_t sample[2] = {i < kSamples / 2 ? first : second, 0};
		data.append(reinterpret_cast<const char*>(sample), sizeof(sample));
	}
	folder.Write(name + ".sigmf-data", data);
	return folder.Write(name + ".sigmf-meta", R"({"global": {"core:datatype": "ci16_le", "core:sample_rate": 1e6}})");
}

static bool WaitForLevels(const FileEnvelope& envelope)
{
	for (int round = 0; round < 5000 && envelope.Levels().empty(); ++round)
		std::this_thread::sleep_for(1ms);
	return !envelope.Levels().empty();
}

TEST(EnvelopeFollowsTheLevelAlongTheFile)
{
	const test::TemporaryFolder folder;
	// The second half 20 dB louder
	const std::filesystem::path steps = WriteSteps(folder, "steps", 300, 3000);
	FileEnvelope envelope;
	CHECK(envelope.Levels().empty());
	envelope.Measure(steps, dsp::SampleFormat::Ci16);
	CHECK(WaitForLevels(envelope));
	const std::span<const float> levels = envelope.Levels();
	CHECK_EQUAL(levels.size(), size_t(FileEnvelope::kPointCount));
	if (levels.size() != FileEnvelope::kPointCount)
		return;
	// 3 dB of room below and above the 20 dB
	for (size_t point = 0; point < 450; ++point)
		CHECK_NEAR(levels[point], 3.0f / 26, 0.002f);
	for (size_t point = 550; point < levels.size(); ++point)
		CHECK_NEAR(levels[point], 23.0f / 26, 0.002f);

	// The same once more is still known, another format is measured again
	envelope.Measure(steps, dsp::SampleFormat::Ci16);
	CHECK(!envelope.Levels().empty());
	envelope.Measure(steps, dsp::SampleFormat::Ci8);
	CHECK(envelope.Levels().empty());
	CHECK(WaitForLevels(envelope));
	// Read as ci8, a ci16 sample (300, 0) becomes (44, 1) and (0, 0), and (3000, 0) becomes (-72, 11) and (0, 0). That
	// step is narrower than the smallest range, which centres it.
	const float stepDb = 10 * std::log10((72.0f * 72 + 11 * 11) / (44.0f * 44 + 1 * 1));
	const float halfStep = stepDb / 2 / FileEnvelope::kMinRangeDb;
	CHECK_NEAR(envelope.Levels().front(), 0.5f - halfStep, 0.002f);
	CHECK_NEAR(envelope.Levels().back(), 0.5f + halfStep, 0.002f);
	// Read as cf32, a sample is twice as large as the file says, and the last piece must still end within the file
	envelope.Measure(steps, dsp::SampleFormat::Cf32);
	CHECK(WaitForLevels(envelope));
}

TEST(SteadyFileHasAFlatEnvelope)
{
	const test::TemporaryFolder folder;
	FileEnvelope envelope;
	// 1 dB is no more than noise
	envelope.Measure(WriteSteps(folder, "steady", 1000, 1122), dsp::SampleFormat::Ci16);
	CHECK(WaitForLevels(envelope));
	CHECK_NEAR(envelope.Levels().front(), 0.5f - 0.5f / 12, 0.002f);
	CHECK_NEAR(envelope.Levels().back(), 0.5f + 0.5f / 12, 0.002f);

	// Nothing is known of a file that can't be read
	envelope.Measure(folder.Path() / "missing.sigmf-meta", dsp::SampleFormat::Ci16);
	std::this_thread::sleep_for(50ms);
	CHECK(envelope.Levels().empty());
	envelope.Clear();
	CHECK(envelope.Levels().empty());
}
