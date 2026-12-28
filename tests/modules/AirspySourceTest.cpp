// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RealToIqConverter12Bit.hpp"
#include "dsp/SignalLevel.hpp"
#include "modules/ProcessingThread.hpp"
#include "modules/sources/airspy/AirspyLibrary.hpp"
#include "modules/sources/airspy/AirspySource.hpp"
#include "support/AllocationCounter.hpp"
#include "support/FakeAirspy.hpp"
#include "support/StreamCollector.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstring>
#include <functional>
#include <iterator>
#include <mutex>
#include <numbers>
#include <ranges>

// Only what differs from the HackRF: HackRfSourceTest covers what all SDRs share

using namespace std::chrono_literals;
using dsp::RunEnd;
using modules::AirspyGainMode;
using modules::AirspySettings;
using modules::AirspySource;
using modules::IqStreamKind;
using modules::SourceState;
using test::AirspyDesk;
using test::StreamCollector;

static const std::string kAirspySerial = "744c60c821534d4f";
constexpr int kAirspyBlockSamples = AirspyDesk::kShortTransfer / 2;

static void UpdateUntil(AirspySource& source, const std::function<bool()>& isDone)
{
	CHECK(test::UpdateUntil(source, isDone));
}

static void UpdateUntil(AirspySource& source, SourceState state)
{
	UpdateUntil(source, [&source, state] { return source.GetStatus().state == state; });
}

static void CloseAndWait(AirspySource& source)
{
	source.Close();
	UpdateUntil(source, [&source] { return source.IsClosed(); });
}

// An Airspy that is plugged in, and the thread that works with it
struct AirspyTester
{
	// Until the source has looked at its device, so that this doesn't get into the calls of a test
	void Settle(AirspySource& source)
	{
		UpdateUntil(source, [&source] { return !source.Report().firmware.IsEmpty(); });
		desk.TakeCalls();
	}

	void Change(AirspySource& source, const std::function<void(AirspySettings&)>& edit,
		const std::vector<std::string>& calls)
	{
		AirspySettings settings = source.Settings();
		edit(settings);
		source.SetSettings(settings);
		std::vector<std::string> made;
		UpdateUntil(source, [&]
		{
			std::ranges::copy(desk.TakeCalls(), std::back_inserter(made));
			return made.size() >= calls.size();
		});
		CHECK(made == calls);
	}

	AirspyDesk desk{{kAirspySerial}};
	modules::AirspyControl control{std::make_unique<test::FakeAirspyLibrary>(desk), 20ms};
};

// The device has no signal yet in its first transfer, so that is thrown away
constexpr int kFirstTransfer = 1;

// The IQ samples that have to come out, if these transfers arrive one after the other
static std::vector<std::byte> ConvertTransfers(int first, int count, int transferSamples = AirspyDesk::kShortTransfer)
{
	dsp::RealToIqConverter12Bit converter;
	std::vector<int16_t> components(static_cast<size_t>(count) * static_cast<size_t>(transferSamples));
	for (int i = 0; i < count; ++i)
	{
		const std::vector<int16_t> samples = test::FakeAirspyDevice::Transfer(first + i, transferSamples);
		converter.Process(samples, &components[static_cast<size_t>(i) * samples.size()]);
	}
	const std::span<const std::byte> bytes = std::as_bytes(std::span(components));
	return {bytes.begin(), bytes.end()};
}

TEST(AirspyProviderListsItsDevices)
{
	AirspyDesk desk({kAirspySerial});
	modules::AirspyProvider provider(std::make_unique<test::FakeAirspyLibrary>(desk));
	const std::vector<modules::SourceDevice> devices = provider.Devices();
	CHECK_EQUAL(devices.size(), 1u);
	CHECK_EQUAL(devices[0].id, kAirspySerial);
	CHECK_EQUAL(devices[0].label, "Airspy R2 · 4d4f");
	CHECK_EQUAL(provider.Name(), "Airspy R2");
	test::TestContext app;
	CHECK_EQUAL(provider.Create(app.context, kAirspySerial)->TypeId(), "airspy");
}

TEST(AirspyDeliversIq)
{
	AirspyTester tester;
	tester.desk.countAllocations = test::AllocationCount;
	AirspySource source(tester.control, kAirspySerial);
	source.SetSettings({.suppressesSpurs = false});
	tester.Settle(source);
	CHECK_EQUAL(source.GetStatus().device.View(), "Airspy R2 · fw 1.0.0-rc10-6");

	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"open " + kAirspySerial, "rate 10000000",
		"frequency 100000000", "auto-lna off", "auto-mixer off", "lna 12", "mixer 4", "vga 5", "bias-t off", "start",
		"filter 57"}));
	UpdateUntil(source, [&record] { return record.TotalSamples() >= 20 * kAirspyBlockSamples; });
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"stop", "bias-t off"}));
	CHECK_EQUAL(tester.desk.openCount, 0);
	CloseAndWait(source);
	record.Close();

	const StreamCollector::Run run = record.Runs()[0];
	CHECK(run.stream.format == dsp::SampleFormat::Ci16);
	CHECK_EQUAL(run.stream.sampleRate, 10e6);
	CHECK_EQUAL(run.stream.effectiveBits, 12.0f);
	CHECK_EQUAL(run.lostSamples, 0u);
	CHECK(run.bytes == ConvertTransfers(kFirstTransfer, static_cast<int>(run.blocks.size())));
	for (size_t i = 0; i < run.blocks.size(); ++i)
	{
		CHECK_EQUAL(run.blocks[i].firstSample, i * kAirspyBlockSamples);
		CHECK_EQUAL(run.blocks[i].centerFrequency, 100e6);
		CHECK(!run.blocks[i].samplesLost && !run.blocks[i].mirrored && !run.blocks[i].retuned);
	}
	// Nothing may hold up the thread that brings the samples
	CHECK_EQUAL(tester.desk.allocationCount, 0u);
}

TEST(AirspyThatCannotPackDeliversTheSame)
{
	AirspyTester tester;
	tester.desk.canPack = false;
	tester.desk.countAllocations = test::AllocationCount;
	AirspySource source(tester.control, kAirspySerial);
	source.SetSettings({.suppressesSpurs = false});
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() >= 5 * kAirspyBlockSamples; });
	UpdateUntil(source, [&source] { return source.AdcLevel().peak > 0; });
	CHECK_EQUAL(source.AdcLevel().peak, 0.5f);
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	CloseAndWait(source);
	record.Close();
	const StreamCollector::Run run = record.Runs()[0];
	CHECK(run.bytes == ConvertTransfers(kFirstTransfer, static_cast<int>(run.blocks.size())));
	CHECK_EQUAL(tester.desk.allocationCount, 0u);
}

// The session takes a transfer in pieces. The device's real transfers have eight.
TEST(AirspyTakesTransfersOfSeveralPieces)
{
	constexpr int kTransferSamples = 2 * static_cast<int>(dsp::RealToIqConverter12Bit::kPieceSamples) + 2048;
	const std::vector<int16_t> firstTransfer = test::FakeAirspyDevice::Transfer(kFirstTransfer, kTransferSamples);
	const dsp::SignalLevel level = dsp::MeasureLevel(firstTransfer);
	for (const bool canPack : {true, false})
	{
		AirspyTester tester;
		tester.desk.canPack = canPack;
		tester.desk.transferSamples = kTransferSamples;
		AirspySource source(tester.control, kAirspySerial);
		source.SetSettings({.suppressesSpurs = false});
		StreamCollector record(source.RecordStream());
		source.Start();
		UpdateUntil(source, [&record] { return record.TotalSamples() >= 3 * kTransferSamples / 2; });
		UpdateUntil(source, [&source] { return source.AdcLevel().peak > 0; });
		CHECK_EQUAL(source.AdcLevel().peak, level.peak);
		CHECK_NEAR(source.AdcLevel().power / level.power, 1, 0.1); // each transfer has other noise
		CloseAndWait(source);
		record.Close();
		const StreamCollector::Run run = record.Runs()[0];
		CHECK_EQUAL(run.blockLengths[0], kTransferSamples / 2);
		CHECK(run.bytes == ConvertTransfers(kFirstTransfer, static_cast<int>(run.blocks.size()), kTransferSamples));
	}
}

TEST(AirspyBeginsEveryRunAfresh)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	source.SetSettings({.suppressesSpurs = false});
	StreamCollector record(source.RecordStream());
	for (int i = 0; i < 2; ++i)
	{
		const uint64_t enough = record.TotalSamples() + 3 * kAirspyBlockSamples;
		source.Start();
		UpdateUntil(source, [&record, enough] { return record.TotalSamples() >= enough; });
		source.Stop();
		UpdateUntil(source, SourceState::Stopped);
	}
	CloseAndWait(source);
	record.Close();
	const std::vector<StreamCollector::Run> runs = record.Runs();
	CHECK_EQUAL(runs.size(), 2u);
	for (const StreamCollector::Run& run : runs)
		CHECK(run.bytes == ConvertTransfers(kFirstTransfer, static_cast<int>(run.blocks.size())));
}

// Keeps every block, more than a consumer may, until it is told to let go of them
class BlockHoarder final : public modules::IBlockProcessor
{
public:
	explicit BlockHoarder(dsp::BlockStream& stream) : _thread(*this, "hoarder")
	{
		_thread.SetInput(&stream, 500ms);
	}

	size_t HeldCount() const
	{
		const std::scoped_lock lock(_mutex);
		return _held.size();
	}

	void LetGo()
	{
		const std::scoped_lock lock(_mutex);
		_held.clear();
	}

	void Close()
	{
		_thread.Close();
		while (!_thread.IsClosed())
			std::this_thread::sleep_for(1ms);
		LetGo();
	}

	void ApplySettings() override {}
	void StreamStarted(const dsp::StreamInfo&) override {}

	void Process(const dsp::Block& block) override
	{
		const std::scoped_lock lock(_mutex);
		_held.emplace_back(&block);
	}

	void SamplesLost(uint64_t) override {}
	void StreamEnded(dsp::RunEnd) override { LetGo(); }

private:
	mutable std::mutex _mutex;
	std::vector<dsp::BlockRef> _held;
	modules::ProcessingThread _thread; // last, so that it ends first
};

// Until there was no free block for some transfers, and then one again
static void LoseBlocks(AirspyTester& tester, AirspySource& source, const StreamCollector& record)
{
	const auto lostSamples = [&record]
	{
		const std::vector<StreamCollector::Run> runs = record.Runs();
		return runs.empty() ? 0 : runs[0].lostSamples;
	};
	const uint64_t lostBefore = lostSamples();
	BlockHoarder hoarder(source.RecordStream());
	size_t sentBefore = tester.desk.SendTimes().size(); // when the hoarder let go last
	UpdateUntil(source, [&]
	{
		const size_t sentCount = tester.desk.SendTimes().size();
		if (sentCount >= sentBefore + hoarder.HeldCount() + 10)
		{
			hoarder.LetGo();
			sentBefore = sentCount;
		}
		return lostSamples() > lostBefore;
	});
	hoarder.Close();
}

// The filter also needs the samples that nobody gets
TEST(AirspyGoesOnRightAfterItHadNoBlock)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	source.SetSettings({.suppressesSpurs = false});
	StreamCollector record(source.RecordStream());
	source.Start();
	LoseBlocks(tester, source, record);
	CloseAndWait(source);
	record.Close();

	const StreamCollector::Run run = record.Runs()[0];
	constexpr size_t kBlockBytes = kAirspyBlockSamples * 2 * sizeof(int16_t);
	const int transferCount = static_cast<int>(run.blocks.back().firstSample / kAirspyBlockSamples) + 1;
	const std::vector<std::byte> expected = ConvertTransfers(kFirstTransfer, transferCount);
	for (size_t i = 0; i < run.blocks.size(); ++i)
	{
		const std::span<const std::byte> received = std::span(run.bytes).subspan(i * kBlockBytes, kBlockBytes);
		const size_t place = run.blocks[i].firstSample / kAirspyBlockSamples * kBlockBytes;
		CHECK(std::ranges::equal(received, std::span(expected).subspan(place, kBlockBytes)));
	}
}

TEST(AirspyLeavesAGapForWhatLibairspyLost)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	source.SetSettings({.suppressesSpurs = false});
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() >= 5 * kAirspyBlockSamples; });
	tester.desk.transfersToLose = 3;
	UpdateUntil(source, [&record] { return record.Runs()[0].lostSamples > 0; });
	const uint64_t enough = record.TotalSamples() + 5 * kAirspyBlockSamples;
	UpdateUntil(source, [&record, enough] { return record.TotalSamples() >= enough; });
	CHECK_EQUAL(source.GetStatus().hardwareGaps, 0u);
	CloseAndWait(source);
	record.Close();

	const StreamCollector::Run run = record.Runs()[0];
	CHECK_EQUAL(run.lostSamples, 3u * kAirspyBlockSamples);
	const auto gap = std::ranges::adjacent_find(run.blocks, [](const dsp::BlockInfo& a, const dsp::BlockInfo& b)
	{
		return b.firstSample != a.firstSample + kAirspyBlockSamples;
	});
	const int beforeGap = static_cast<int>(gap - run.blocks.begin()) + 1;
	const int afterGap = static_cast<int>(run.blocks.size()) - beforeGap;
	CHECK_EQUAL(run.blocks[static_cast<size_t>(beforeGap)].firstSample,
		static_cast<uint64_t>(beforeGap + 3) * kAirspyBlockSamples);
	// Behind it, the filter begins afresh, so nothing from before the gap gets into the samples
	std::vector<std::byte> expected = ConvertTransfers(kFirstTransfer, beforeGap);
	std::ranges::copy(ConvertTransfers(kFirstTransfer + beforeGap + 3, afterGap), std::back_inserter(expected));
	CHECK(run.bytes == expected);
}

// The average power of each block, in steps of the converter
static std::vector<double> BlockPowers(const StreamCollector::Run& run)
{
	std::vector<double> powers;
	const std::byte* bytes = run.bytes.data();
	for (const int length : run.blockLengths)
	{
		double sum = 0;
		for (int i = 0; i < length; ++i)
		{
			std::complex<double> sample;
			if (run.stream.format == dsp::SampleFormat::Ci16)
			{
				std::array<int16_t, 2> components;
				std::memcpy(&components, bytes, sizeof(components));
				sample = {components[0] / 8.0, components[1] / 8.0}; // the conversion halves them
			}
			else
			{
				std::complex<float> value;
				std::memcpy(&value, bytes, sizeof(value));
				sample = std::complex<double>(value) * 4096.0;
			}
			sum += std::norm(sample);
			bytes += dsp::BytesPerSample(run.stream.format);
		}
		powers.push_back(sum / length);
	}
	return powers;
}

// With the pattern of the fake Airspy, and only its noise
constexpr double kPowerWithSpurs = 300;
constexpr double kPowerOfNoise = 4;

// An Airspy whose transfers are as long as makes the pattern begin somewhere else in each one
struct SpurTester : AirspyTester
{
	static constexpr int kTransferSamples = 2 * 12'288 + 2048;
	static constexpr uint64_t kWindow = 8 * 6144; // IQ samples, after which the pattern is known
	static constexpr int kLearningBlocks = 2 * kWindow / kTransferSamples + 1; // until none has it any more

	SpurTester()
	{
		desk.hasSpurs = true;
		desk.transferSamples = kTransferSamples;
	}

	// Until the stream has got so many more samples
	void Receive(AirspySource& source, const StreamCollector& stream, uint64_t count)
	{
		const uint64_t enough = stream.TotalSamples() + count;
		UpdateUntil(source, [&stream, enough] { return stream.TotalSamples() >= enough; });
	}
};

TEST(AirspyRemovesItsSpurs)
{
	struct Case
	{
		double rate;
		int decimation;
		bool isOn;
	};
	const Case cases[] = {
		{12e6, 1, true}, {10e6, 1, true}, {6e6, 1, true}, {12e6, 4, true}, {6e6, 2, true}, {12e6, 1, false},
		{2.5e6, 1, true}};
	for (const bool canPack : {true, false})
	{
		SpurTester tester;
		tester.desk.canPack = canPack;
		tester.desk.countAllocations = test::AllocationCount;
		AirspySource source(tester.control, kAirspySerial);
		for (const auto& [rate, decimation, isOn] : cases)
		{
			source.SetSettings({.suppressesSpurs = isOn, .sampleRate = rate, .decimation = decimation});
			StreamCollector dsp(source.DspStream());
			StreamCollector record(source.RecordStream());
			source.Start();
			tester.Receive(source, record, 2 * SpurTester::kWindow / static_cast<uint64_t>(decimation));
			source.Stop();
			UpdateUntil(source, SourceState::Stopped);
			dsp.Close();
			record.Close();
			for (const StreamCollector* stream : {&dsp, &record})
			{
				// The decimated part has a share of the pattern and of the noise
				const std::vector<double> powers = BlockPowers(stream->Runs()[0]);
				CHECK(powers[1] * decimation > kPowerWithSpurs);
				const bool isRemoved = isOn && rate != 2.5e6;
				CHECK_EQUAL(powers.back() * decimation < 2 * kPowerOfNoise, isRemoved);
				CHECK_EQUAL(powers.back() * decimation > kPowerWithSpurs, !isRemoved);
			}
		}
		CloseAndWait(source);
		CHECK_EQUAL(tester.desk.allocationCount, 0u);
	}
}

TEST(AirspyLearnsItsSpursAfreshInEveryRun)
{
	SpurTester tester;
	AirspySource source(tester.control, kAirspySerial);
	StreamCollector record(source.RecordStream());
	for (int i = 0; i < 2; ++i)
	{
		source.Start();
		tester.Receive(source, record, 2 * SpurTester::kWindow);
		source.Stop();
		UpdateUntil(source, SourceState::Stopped);
	}
	CloseAndWait(source);
	record.Close();
	for (const StreamCollector::Run& run : record.Runs())
	{
		const std::vector<double> powers = BlockPowers(run);
		CHECK(powers[1] > kPowerWithSpurs);
		CHECK(powers.back() < 2 * kPowerOfNoise);
	}
}

// What is known to be missing only moves the pattern
TEST(AirspyKeepsItsSpursAwayAfterAGap)
{
	SpurTester tester;
	AirspySource source(tester.control, kAirspySerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	tester.Receive(source, record, 2 * SpurTester::kWindow);
	tester.desk.transfersToLose = 3;
	UpdateUntil(source, [&record] { return record.Runs()[0].lostSamples > 0; });
	tester.Receive(source, record, SpurTester::kTransferSamples);
	LoseBlocks(tester, source, record);
	tester.Receive(source, record, SpurTester::kTransferSamples);
	CloseAndWait(source);
	record.Close();
	const std::vector<double> powers = BlockPowers(record.Runs()[0]);
	CHECK(std::ranges::max(powers | std::views::drop(SpurTester::kLearningBlocks)) < 2 * kPowerOfNoise);
}

TEST(AirspyNoticesALossThatNobodyReports)
{
	SpurTester tester;
	AirspySource source(tester.control, kAirspySerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	tester.Receive(source, record, 12 * SpurTester::kWindow);
	tester.desk.samplesToLose = 1000;
	tester.Receive(source, record, 5 * SpurTester::kWindow);
	CloseAndWait(source);
	record.Close();
	const std::vector<double> powers = BlockPowers(record.Runs()[0]);
	const auto isBad = [](double power) { return power > kPowerWithSpurs; };
	// The loss can be anywhere in a window, and the next two have to agree before the pattern is learned afresh
	constexpr int kBlocks = 3 * SpurTester::kWindow / (SpurTester::kTransferSamples / 2) + 1;
	const auto badCount = std::ranges::count_if(powers | std::views::drop(SpurTester::kLearningBlocks), isBad);
	CHECK(badCount >= 1);
	CHECK(badCount <= kBlocks);
	CHECK(powers.back() < 2 * kPowerOfNoise);
}

// Also while the baseband recorder holds the source
TEST(AirspySwitchesItsSpurSuppressionWhileItReceives)
{
	SpurTester tester;
	AirspySource source(tester.control, kAirspySerial);
	StreamCollector record(source.RecordStream());
	source.Start();
	source.SetLock("Baseband");
	for (const bool isOn : {true, false, true})
	{
		source.SetSettings({.suppressesSpurs = isOn});
		CHECK_EQUAL(source.Settings().suppressesSpurs, isOn);
		tester.Receive(source, record, 4 * SpurTester::kWindow);
		const double power = BlockPowers(record.Runs()[0]).back();
		CHECK(isOn ? power < 2 * kPowerOfNoise : power > kPowerWithSpurs);
	}
	CloseAndWait(source);
	record.Close();
	CHECK_EQUAL(record.Runs().size(), 1u);
	CHECK_EQUAL(record.Runs()[0].lostSamples, 0u);
}

// What is left of a carrier in the DSP stream, if it is where it is expected
struct FoundCarrier
{
	double amplitude; // about 0 if it is elsewhere
	double offset; // Hz, how far it is from there
	double rest; // the power of everything else, as a part of the carrier's
};

static FoundCarrier FindCarrier(const StreamCollector::Run& run, double rf)
{
	constexpr size_t kSettling = 128; // until the filters are full
	constexpr size_t kHalf = 256;
	std::vector<std::complex<float>> samples(kSettling + 2 * kHalf);
	// Only these need to be complete: on a busy computer, the front-end may lose a later block
	size_t received = 0;
	for (size_t i = 0; received < samples.size(); ++i)
	{
		CHECK_EQUAL(run.blocks[i].firstSample, received);
		received += static_cast<size_t>(run.blockLengths[i]);
	}
	std::memcpy(samples.data(), run.bytes.data(), samples.size() * sizeof(samples[0]));
	const double turnsPerSample = (rf - run.blocks[0].centerFrequency) / run.stream.sampleRate;
	const auto average = [&](size_t first)
	{
		std::complex<double> sum;
		for (size_t i = first; i < first + kHalf; ++i)
			sum += std::complex<double>(samples[i]) *
				std::polar(1.0, -2 * std::numbers::pi * turnsPerSample * static_cast<double>(i));
		return sum / static_cast<double>(kHalf);
	};
	const std::complex<double> first = average(kSettling);
	const std::complex<double> second = average(kSettling + kHalf);
	double power = 0;
	for (size_t i = kSettling; i < samples.size(); ++i)
		power += std::norm(samples[i]) / (2.0 * kHalf);
	const double carrierPower = (std::norm(first) + std::norm(second)) / 2;
	return {.amplitude = std::abs(first),
		.offset = std::arg(second * std::conj(first)) / (2 * std::numbers::pi * kHalf) * run.stream.sampleRate,
		.rest = power / carrierPower - 1};
}

// From the antenna to the DSP stream, so that nothing on the way moves or mirrors a signal
TEST(AirspyShowsACarrierWhereItIs)
{
	struct Case
	{
		dsp::Converter converter;
		double center;
		double place; // of the carrier, from the centre, as a part of the span
		double ppm;
	};
	const Case cases[] = {
		{{}, 100e6, 0.3, 0},
		{{}, 1000e6, -0.4, 100},
		{{dsp::Converter::Mixing::LoMinusSdr, 1000e6}, 400e6, 0.3, -100},
	};
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	for (const double rate : modules::kAirspySampleRates)
	{
		for (int decimation = 1; decimation <= modules::kAirspyMaxDecimation; decimation *= 2)
		{
			for (const auto& [converter, center, place, ppm] : cases)
			{
				const double offset = place * rate / decimation;
				tester.desk.carrier = converter.ToTuner(center + offset);
				tester.desk.ppm = ppm;
				source.SetSettings({.sampleRate = rate, .decimation = decimation, .ppm = ppm});
				source.Tune(converter.ToTuner(center), converter);
				StreamCollector dsp(source.DspStream());
				source.Start();
				UpdateUntil(source, [&dsp] { return dsp.TotalSamples() >= 640; });
				source.Stop();
				UpdateUntil(source, SourceState::Stopped);
				dsp.Close();

				const StreamCollector::Run run = dsp.Runs()[0];
				CHECK_EQUAL(run.stream.sampleRate, rate / decimation);
				CHECK_EQUAL(run.blocks[0].centerFrequency, center);
				// The rate can't be corrected for the clock, so the distance from the centre keeps its error
				const FoundCarrier found = FindCarrier(run, center + offset / (1 + ppm * 1e-6));
				CHECK_NEAR(found.amplitude, 0.25, 0.001);
				CHECK_NEAR(found.offset, 0, 1); // the device is tuned in steps of 1 Hz
				CHECK(found.rest < 3e-7); // the converter's 12 bits alone make 1.6e-7
			}
		}
	}
	CloseAndWait(source);
}

TEST(AirspySetsItsGains)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.TakeCalls();

	const auto setMode = [](AirspyGainMode mode)
	{
		return [mode](AirspySettings& settings) { modules::SetAirspyGainMode(settings, mode); };
	};
	tester.Change(source, [](AirspySettings& settings) { settings.gainLevel = 15; },
		{"lna 14", "mixer 10", "vga 7"});
	tester.Change(source, setMode(AirspyGainMode::Linear), {"lna 9", "mixer 6", "vga 11"});
	// Nothing changes until the user moves a slider
	tester.Change(source, setMode(AirspyGainMode::Manual), {});
	CHECK((source.Settings().manualGains == modules::AirspyGains{.lna = 9, .mixer = 6, .vga = 11}));
	tester.Change(source, [](AirspySettings& settings) { settings.manualGains.vga = 3; }, {"vga 3"});
	tester.Change(source, [](AirspySettings& settings) { settings.isLnaAutomatic = true; }, {"auto-lna on"});
	// The tuner would ignore it
	tester.Change(source, [](AirspySettings& settings) { settings.manualGains.lna = 2; }, {});
	tester.Change(source, [](AirspySettings& settings) { settings.isMixerAutomatic = true; }, {"auto-mixer on"});
	tester.Change(source, [](AirspySettings& settings) { settings.isLnaAutomatic = false; }, {"auto-lna off", "lna 2"});
	// The presets set every stage, and the level is the one from before
	tester.Change(source, setMode(AirspyGainMode::Sensitive), {"auto-mixer off", "lna 14", "mixer 10", "vga 7"});
	tester.Change(source, [](AirspySettings& settings) { settings.biasTee = true; }, {"bias-t on"});
	CloseAndWait(source);
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"stop", "bias-t off"}));
}

TEST(AirspySwitchesItsBiasTeeOffAfterAFailure)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	source.SetSettings({.biasTee = true});
	tester.desk.FailAt("start");
	source.Start();
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.GetStatus().error.View(), "start failed");
	const std::vector<std::string> calls = tester.desk.TakeCalls();
	CHECK_EQUAL(calls[calls.size() - 3], "bias-t on");
	CHECK_EQUAL(calls.back(), "bias-t off");

	tester.desk.FailAt("");
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.FailAt("frequency");
	source.Tune(200e6, {});
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(tester.desk.TakeCalls().back(), "bias-t off");
	CloseAndWait(source);
}

TEST(AirspyThatRefusesItsRateStops)
{
	AirspyTester tester;
	tester.desk.FailAt("rate");
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	source.Start();
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.GetStatus().error.View(), "rate failed");
	CloseAndWait(source);
}

TEST(AirspyWithOldFirmwareSaysWhichRatesItLacks)
{
	AirspyTester tester{.desk{{kAirspySerial}, "1.0.0-rc6"}};
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	const std::pair<double, std::string> errors[] = {
		{12e6, "12 MS/s needs firmware 1.0.0-rc7 or newer, but this Airspy has 1.0.0-rc6"},
		{6e6, "6 MS/s needs firmware 1.0.0-rc7 or newer, but this Airspy has 1.0.0-rc6"},
	};
	for (const auto& [rate, error] : errors)
	{
		source.SetSettings({.sampleRate = rate});
		source.Start();
		UpdateUntil(source, SourceState::Stopped);
		CHECK_EQUAL(source.GetStatus().error.View(), error);
		// The device was never asked for it
		CHECK(!std::ranges::contains(tester.desk.TakeCalls(), "rate " + std::to_string(static_cast<int>(rate))));
	}
	for (const double rate : {10e6, 2.5e6})
	{
		source.SetSettings({.sampleRate = rate});
		source.Start();
		UpdateUntil(source, SourceState::Running);
		CHECK(source.GetStatus().error.IsEmpty());
		source.Stop();
		UpdateUntil(source, SourceState::Stopped);
	}
	CloseAndWait(source);
}

TEST(AirspyFirmwareHasAllRatesFromItsSeventhCandidateOn)
{
	for (const char* const firmware : {"0.9.9", "1.0.0-rc3", "1.0.0-rc5", "1.0.0-rc6", "1.0.0-rc6-2"})
	{
		CHECK(modules::AirspyFirmwareHasRate(firmware, 10e6));
		CHECK(modules::AirspyFirmwareHasRate(firmware, 2.5e6));
		CHECK(!modules::AirspyFirmwareHasRate(firmware, 12e6));
		CHECK(!modules::AirspyFirmwareHasRate(firmware, 6e6));
	}
	// Also while the version isn't known yet, or if it says nothing
	for (const char* const firmware :
		{"1.0.0-rc7", "1.0.0-rc10", "1.0.0-rc10-6", "1.0.0", "1.1.0", "", "something else"})
	{
		for (const double rate : modules::kAirspySampleRates)
			CHECK(modules::AirspyFirmwareHasRate(firmware, rate));
	}
}

TEST(AirspySetsItsFilterWhileItReceives)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
	CHECK_EQUAL(tester.desk.TakeCalls().back(), "filter 57");
	const auto setWidth = [](double width)
	{
		return [width](AirspySettings& settings) { settings.filterWidth = width; };
	};
	tester.Change(source, setWidth(9.9e6), {"filter 59"});
	tester.Change(source, setWidth(7.7e6), {"filter 48"});
	// The same as the automatic one
	tester.Change(source, setWidth(9.4e6), {"filter 57"});
	tester.Change(source, setWidth(0), {});
	CHECK_EQUAL(record.Runs().size(), 1u);

	// A start brings back the filter of the firmware, so every run sets it again
	tester.Change(source, [](AirspySettings& settings) { settings.decimation = 2; },
		{"stop", "bias-t off", "rate 10000000", "frequency 98400000", "auto-lna off", "auto-mixer off", "lna 12",
		"mixer 4", "vga 5", "bias-t off", "start", "filter 35"});
	CloseAndWait(source);
	record.Close();
}

TEST(AirspyWhoseFilterCannotBeSetStops)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	tester.desk.FailAt("filter");
	source.Start();
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.GetStatus().error.View(), "filter failed");
	const std::vector<std::string> calls = tester.desk.TakeCalls();
	CHECK((std::vector<std::string>(calls.end() - 4, calls.end()) ==
		std::vector<std::string>({"start", "filter 57", "stop", "bias-t off"})));
	CHECK_EQUAL(tester.desk.openCount, 0);

	tester.desk.FailAt("");
	source.Start();
	UpdateUntil(source, SourceState::Running);
	CHECK(source.GetStatus().error.IsEmpty());
	tester.desk.TakeCalls();
	tester.desk.FailAt("filter");
	source.SetSettings({.filterWidth = 8e6});
	UpdateUntil(source, SourceState::Stopped);
	CHECK_EQUAL(source.GetStatus().error.View(), "filter failed");
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"filter 50", "stop", "bias-t off"}));
	CloseAndWait(source);
}

TEST(AirspyKeepsThePartNearTheUpperEdge)
{
	const std::pair<double, std::array<double, 5>> expected[] = {
		{12e6, {0, 2.1e6, 3.6e6, 4.35e6, 4.725e6}},
		{10e6, {0, 1.6e6, 2.85e6, 3.475e6, 3.7875e6}},
		{6e6, {0, 0.6e6, 1.35e6, 1.725e6, 1.9125e6}},
		{2.5e6, {0, 0, 0.0375e6, 0.19375e6, 0.271875e6}},
	};
	for (const auto& [rate, centers] : expected)
	{
		int decimation = 1;
		for (const double center : centers)
		{
			CHECK_EQUAL(modules::AirspyKeptCenter({.sampleRate = rate, .decimation = decimation}), center);
			// The tuner's oscillator is at the upper edge of the span. Below this, the firmware can't tune it.
			const double lowest = modules::AirspyTypes::kTunerRange.lowest;
			CHECK(lowest - center + rate / 2 >= 27.66e6);
			decimation *= 2;
		}
	}
}

TEST(AirspyOffersTheFiltersThatSuitItsSpan)
{
	struct Offer
	{
		size_t count;
		double narrowest;
	};
	struct Case
	{
		double rate;
		double widest;
		std::array<Offer, 5> offers; // without decimation, with 2x, 4x, 8x and 16x
	};
	const Case cases[] = {
		{12e6, 11.1e6, {{{30, 6.0e6}, {34, 4.0e6}, {49, 2.4e6}, {52, 2.1e6}, {52, 2.1e6}}}},
		{10e6, 9.9e6, {{{28, 5.8e6}, {35, 3.4e6}, {47, 2.2e6}, {48, 2.1e6}, {48, 2.1e6}}}},
		{6e6, 6.0e6, {{{14, 3.0e6}, {20, 2.4e6}, {23, 2.1e6}, {23, 2.1e6}, {23, 2.1e6}}}},
		{2.5e6, 2.5e6, {{{5, 2.1e6}, {5, 2.1e6}, {5, 2.1e6}, {5, 2.1e6}, {5, 2.1e6}}}},
	};
	for (const Case& expected : cases)
	{
		int decimation = 1;
		for (const Offer& offer : expected.offers)
		{
			const std::span<const double> widths =
				modules::AirspyFilterWidths({.sampleRate = expected.rate, .decimation = decimation});
			CHECK_EQUAL(widths.size(), offer.count);
			CHECK_EQUAL(widths.front(), offer.narrowest);
			CHECK_EQUAL(widths.back(), expected.widest);
			decimation *= 2;
		}
	}
	// Each has a step of its own
	for (const double rate : modules::kAirspySampleRates)
	{
		const AirspySettings settings = {.sampleRate = rate, .decimation = 16};
		int last = -1;
		for (const double width : modules::AirspyFilterWidths(settings))
		{
			const int step = modules::AirspyFilterStep(width);
			CHECK(step > last);
			last = step;
		}
	}
	CHECK_EQUAL(modules::AirspyFilterStep(2.1e6), 1);
	CHECK_EQUAL(modules::AirspyFilterStep(4.0e6), 30);
	CHECK_EQUAL(modules::AirspyFilterStep(5.8e6), 32);
	CHECK_EQUAL(modules::AirspyFilterStep(11.1e6), 63);
}

TEST(AirspyChoosesItsFilter)
{
	// What counts is how wide a filter really is: 2.5 MHz is 2.51, just enough at 12 MS/s with 8x, but 6.0 MHz is 5.97,
	// and 10 MS/s with 2x needs 6.0
	const std::pair<double, std::array<double, 5>> expected[] = {
		{12e6, {11.1e6, 7.1e6, 4.1e6, 2.5e6, 2.1e6}},
		{10e6, {9.4e6, 6.1e6, 3.5e6, 2.3e6, 2.1e6}},
		{6e6, {5.8e6, 4.1e6, 2.5e6, 2.1e6, 2.1e6}},
		{2.5e6, {2.3e6, 2.1e6, 2.1e6, 2.1e6, 2.1e6}},
	};
	for (const auto& [rate, widths] : expected)
	{
		int decimation = 1;
		for (const double width : widths)
		{
			CHECK_EQUAL(modules::AirspyFilterWidth({.sampleRate = rate, .decimation = decimation}), width);
			decimation *= 2;
		}
	}
}

TEST(AirspyKeepsTheFilterThatTheUserWants)
{
	AirspySettings settings = {.sampleRate = 10e6, .filterWidth = 9.9e6};
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 9.9e6);
	settings.decimation = 8;
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 9.9e6);
	// The nearest one that suits the rate and the decimation
	settings.filterWidth = 2.1e6;
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 2.1e6);
	settings.decimation = 2;
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 3.4e6);
	settings.decimation = 1;
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 5.8e6);
	settings.filterWidth = 9.9e6;
	settings.sampleRate = 6e6;
	settings = modules::LimitAirspySettings(settings);
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 6e6);
	settings.sampleRate = 12e6;
	settings = modules::LimitAirspySettings(settings);
	CHECK_EQUAL(modules::AirspyFilterWidth(settings), 9.9e6);

	CHECK_EQUAL(modules::LimitAirspySettings({.filterWidth = 5e6}).filterWidth, 5.8e6);
	CHECK_EQUAL(modules::LimitAirspySettings({.filterWidth = 1}).filterWidth, 2.1e6);
	CHECK_EQUAL(modules::LimitAirspySettings({.filterWidth = 99e6}).filterWidth, 11.1e6);
	CHECK_EQUAL(modules::LimitAirspySettings({.filterWidth = -1}).filterWidth, 0.0);
}

// The values were read back from a device
TEST(AirspyFilterHasTheRegistersOfTheTuner)
{
	using Registers = std::array<uint8_t, 2>;
	CHECK((modules::AirspyFilterRegisters(0) == Registers{0xbf, 0xef}));
	CHECK((modules::AirspyFilterRegisters(32) == Registers{0xbf, 0x6f}));
	CHECK((modules::AirspyFilterRegisters(56) == Registers{0xb7, 0x0f}));
	CHECK((modules::AirspyFilterRegisters(59) == Registers{0xb4, 0x0f}));
	CHECK((modules::AirspyFilterRegisters(63) == Registers{0xb0, 0x0f}));
}

TEST(AirspyBeginsAnotherRunForWhatItCannotChange)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	StreamCollector record(source.RecordStream());
	source.Start();
	const std::vector<std::function<void(AirspySettings&)>> changes = {
		[](AirspySettings& settings) { settings.sampleRate = 12e6; },
		[](AirspySettings& settings) { settings.sampleRate = 6e6; },
		[](AirspySettings& settings) { settings.sampleRate = 2.5e6; },
		[](AirspySettings& settings) { settings.decimation = 4; },
	};
	size_t runCount = 1;
	for (const std::function<void(AirspySettings&)>& change : changes)
	{
		UpdateUntil(source, [&] { return record.Runs().size() == runCount && !record.Runs().back().blocks.empty(); });
		AirspySettings settings = source.Settings();
		change(settings);
		source.SetSettings(settings);
		++runCount;
	}
	UpdateUntil(source, [&] { return record.Runs().size() == runCount && !record.Runs().back().blocks.empty(); });
	CHECK_EQUAL(source.SampleRate(), 625e3);
	CloseAndWait(source);
	record.Close();

	const std::vector<std::string> calls = tester.desk.TakeCalls();
	CHECK_EQUAL(std::ranges::count(calls, "rate 12000000"), 1);
	CHECK_EQUAL(std::ranges::count(calls, "rate 6000000"), 1);
	CHECK_EQUAL(std::ranges::count(calls, "rate 2500000"), 2);
	CHECK_EQUAL(std::ranges::count(calls, "open " + kAirspySerial), 1);
	const std::vector<StreamCollector::Run> runs = record.Runs();
	CHECK_EQUAL(runs[1].stream.sampleRate, 12e6);
	CHECK_EQUAL(runs[2].stream.sampleRate, 6e6);
	CHECK_EQUAL(runs[3].stream.sampleRate, 2.5e6);
	CHECK(runs[4].stream.format == dsp::SampleFormat::Cf32);
	CHECK_EQUAL(runs[4].stream.effectiveBits, 13.0f);
	for (size_t i = 0; i < runs.size(); ++i)
		CHECK(runs[i].ends == std::vector<RunEnd>({i < 4 ? RunEnd::Restarting : RunEnd::Stopped}));
}

TEST(AirspyCorrectsOnlyItsFrequency)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.TakeCalls();
	tester.Change(source, [](AirspySettings& settings) { settings.ppm = 10; }, {"frequency 99999000"});
	CHECK_EQUAL(source.CenterFrequency(), 100e6);
	CloseAndWait(source);
}

TEST(AirspyWithDecimationIsTunedLower)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	tester.Settle(source);
	source.SetSettings({.decimation = 2});
	StreamCollector record(source.RecordStream());
	source.Start();
	UpdateUntil(source, [&record] { return record.TotalSamples() > 0; });
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"open " + kAirspySerial, "rate 10000000",
		"frequency 98400000", "auto-lna off", "auto-mixer off", "lna 12", "mixer 4", "vga 5", "bias-t off", "start",
		"filter 35"}));
	// Only the distance to the antenna's frequency is corrected: the device's own clock makes the 1.6 MHz
	tester.Change(source, [](AirspySettings& settings) { settings.ppm = 10; }, {"frequency 98399000"});
	source.Tune(101e6, {});
	UpdateUntil(source, [&] { return record.Runs()[0].blocks.back().centerFrequency == 101e6; });
	CHECK(tester.desk.TakeCalls() == std::vector<std::string>({"frequency 99398990"}));
	CHECK_EQUAL(source.CenterFrequency(), 101e6);
	CloseAndWait(source);
	record.Close();
	const StreamCollector::Run run = record.Runs()[0];
	CHECK_EQUAL(run.stream.sampleRate, 5e6);
	CHECK_EQUAL(run.blocks[0].centerFrequency, 100e6);
}

TEST(AirspyStaysWithinItsTuner)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	CHECK_EQUAL(source.GetTunableRange().lowest, 21.7e6);
	CHECK_EQUAL(source.GetTunableRange().highest, 1805e6);
	// The same centres at every rate and decimation
	for (const double rate : modules::kAirspySampleRates)
	{
		for (int decimation = 1; decimation <= modules::kAirspyMaxDecimation; decimation *= 2)
		{
			source.SetSettings({.sampleRate = rate, .decimation = decimation});
			source.Tune(1e6, {});
			CHECK_EQUAL(source.CenterFrequency(), 26.7e6);
			CHECK_EQUAL(source.GetTunableRange().lowest, 26.7e6 - rate / decimation / 2);
			source.Tune(5e9, {});
			CHECK_EQUAL(source.CenterFrequency(), 1800e6);
		}
	}
	CloseAndWait(source);
}

TEST(LockedAirspyKeepsItsStream)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	source.SetLock("Baseband");
	source.SetSettings({.gainMode = AirspyGainMode::Linear, .gainLevel = 3, .biasTee = true, .sampleRate = 2.5e6,
		.filterWidth = 2.5e6, .decimation = 8, .ppm = 5});
	source.Tune(200e6, {});
	CHECK((source.Settings() ==
		AirspySettings{.gainMode = AirspyGainMode::Linear, .gainLevel = 3, .biasTee = true}));
	CHECK_EQUAL(source.CenterFrequency(), 100e6);
	source.SetLock("");
	source.SetSettings({.sampleRate = 2.5e6, .filterWidth = 2.5e6});
	CHECK((source.Settings() == AirspySettings{.sampleRate = 2.5e6, .filterWidth = 2.5e6}));
	CloseAndWait(source);
}

TEST(AirspyShowsWhatItsConverterGets)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	CHECK_EQUAL(source.AdcLevel().peak, 0.0f);
	source.Start();
	UpdateUntil(source, [&source] { return source.AdcLevel().peak > 0; });
	CHECK_EQUAL(source.AdcLevel().peak, 0.5f);
	// Evenly spread noise has a third of the power that it would have if all samples were at the peak. A carrier has
	// half of it, and is 1 at full scale.
	CHECK(std::abs(source.AdcLevel().power - 2 * 0.25f / 3) < 0.02f);
	source.Stop();
	UpdateUntil(source, SourceState::Stopped);
	source.Update();
	CHECK_EQUAL(source.AdcLevel().peak, 0.0f);
	CHECK_EQUAL(source.AdcLevel().power, 0.0f);
	CloseAndWait(source);
}

TEST(AirspySettingsStayWithinTheHardware)
{
	const AirspySettings settings = modules::LimitAirspySettings({.gainLevel = 30,
		.manualGains = {.lna = 15, .mixer = -1, .vga = 99}, .sampleRate = 4e6, .decimation = 100, .ppm = -1000});
	CHECK((settings == AirspySettings{.gainLevel = 21, .manualGains = {.lna = 14, .mixer = 0, .vga = 15},
		.sampleRate = 2.5e6, .decimation = 16, .ppm = -100}));
	for (const double rate : modules::kAirspySampleRates)
		CHECK_EQUAL(modules::LimitAirspySettings({.sampleRate = rate}).sampleRate, rate);
	CHECK(modules::LimitAirspySettings({}) == AirspySettings());
	// The manual mode begins where the preset is, also before the user has ever touched it
	CHECK(modules::AirspyGainsOf({}) == AirspySettings().manualGains);
}

TEST(AirspyStateSurvivesSaving)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	const AirspySettings settings = {.gainMode = AirspyGainMode::Manual, .gainLevel = 5,
		.manualGains = {.lna = 1, .mixer = 2, .vga = 3}, .isLnaAutomatic = true, .biasTee = true,
		.suppressesSpurs = false, .sampleRate = 2.5e6, .filterWidth = 9.9e6, .decimation = 2, .ppm = 1.5};
	source.SetSettings(settings);
	const std::string state = source.SaveState();
	// By name, so that the order of the modes may change
	CHECK(state.contains("\"Manual\""));
	AirspySource copy(tester.control, kAirspySerial);
	CHECK(copy.LoadState(state, modules::StateUse::Session).has_value());
	// Except the Bias-T, which is never stored
	AirspySettings expected = settings;
	expected.biasTee = false;
	CHECK(copy.Settings() == expected);
	CHECK(!copy.LoadState("{\"gainMode\": \"Loud\"}", modules::StateUse::Session).has_value());
	CloseAndWait(source);
	CloseAndWait(copy);
}

TEST(AirspyDescribesItsSettings)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Record), "Airspy R2, Sensitive gain 10, spurs suppressed");
	source.SetSettings({.gainMode = AirspyGainMode::Manual, .isMixerAutomatic = true, .biasTee = true});
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Dsp),
		"Airspy R2, LNA 12, mixer auto, VGA 5, Bias-T, spurs suppressed");
	source.SetSettings({.suppressesSpurs = false});
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Record), "Airspy R2, Sensitive gain 10");
	source.SetSettings({.sampleRate = 2.5e6}); // where they can't be
	CHECK_EQUAL(source.DescribeHardware(IqStreamKind::Record), "Airspy R2, Sensitive gain 10");
	CloseAndWait(source);
}

TEST(AirspyThatIsUnpluggedSaysSo)
{
	AirspyTester tester;
	AirspySource source(tester.control, kAirspySerial);
	source.Start();
	UpdateUntil(source, SourceState::Running);
	tester.desk.Unplug(kAirspySerial);
	UpdateUntil(source, SourceState::Unavailable);
	CHECK_EQUAL(source.Report().error.View(), "The Airspy was unplugged");
	CHECK_EQUAL(source.GetStatus().error.View(), "The Airspy isn't connected");
	CloseAndWait(source);
}

TEST(AirspyFirmwareHasAShortVersion)
{
	CHECK_EQUAL(modules::AirspyFirmwareVersion("AirSpy NOS v1.0.0-rc10-6-g4008185 2020-05-08"), "1.0.0-rc10-6");
	CHECK_EQUAL(modules::AirspyFirmwareVersion("AirSpy NOS v1.0.0"), "1.0.0");
	CHECK_EQUAL(modules::AirspyFirmwareVersion("something else"), "something else");
}
