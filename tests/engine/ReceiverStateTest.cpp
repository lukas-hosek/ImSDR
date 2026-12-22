// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "support/FakeDemodulator.hpp"
#include "support/FakeSource.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"

#include <array>
#include <set>

using engine::Receiver;
using engine::SourceId;
using test::FakeDemodulator;
using test::FakeSource;
using Mixing = dsp::Converter::Mixing;

static const SourceId kFirst = {"fake", "1"};
static const SourceId kSecond = {"fake", "2"};
static const SourceId kUnplugged = {"fake", "3"};
static const SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

// One start of the app, with two of three SDRs plugged in. A second one can load what the first one has saved.
struct StateTester
{
	StateTester(const SourceId& source = kFirst)
		: registry(test::MakeSources(sources, {{.id = "1", .label = "One"}, {.id = "2", .label = "Two"}})),
		  receiver(registry, app.context, source)
	{
		registry.Add(FakeDemodulator::Type());
		registry.Add(FakeDemodulator::Type<FakeDemodulator::kOtherTypeId>());
		registry.Add(modules::RadioModule::Type());
	}

	FakeSource& Sdr() { return dynamic_cast<FakeSource&>(receiver.Source()); }
	FakeDemodulator& Add(std::string_view typeId = FakeDemodulator::kTypeId)
	{
		return dynamic_cast<FakeDemodulator&>(*receiver.AddDemodulator(typeId));
	}
	FakeDemodulator& Demodulator(size_t index)
	{
		return dynamic_cast<FakeDemodulator&>(*receiver.Demodulators()[index]);
	}

	std::set<FakeSource*> sources;
	modules::ModuleRegistry registry;
	test::TestContext app;
	Receiver receiver;
};

TEST(ReceiverStateHoldsTheDemodulators)
{
	StateTester before;
	before.Add();
	FakeDemodulator& removed = before.Add();
	FakeDemodulator& third = before.Add();
	before.Add(FakeDemodulator::kOtherTypeId);
	before.receiver.RemoveDemodulator(removed);
	third.state = R"({"mode":"am"})";
	before.receiver.MoveBand(third, 101.5e6);
	before.receiver.Select(third);

	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	CHECK_EQUAL(after.receiver.Demodulators().size(), 3u);
	CHECK_EQUAL(after.Demodulator(0).Number(), 1);
	CHECK_EQUAL(after.Demodulator(1).Number(), 3);
	CHECK_EQUAL(after.Demodulator(1).band.center, 101.5e6);
	CHECK_EQUAL(after.Demodulator(1).state, R"({"mode":"am"})");
	CHECK(after.Demodulator(1).input == &after.Sdr().DspStream());
	CHECK(after.receiver.IsSelected(after.Demodulator(1)));
	CHECK_EQUAL(after.Demodulator(2).TypeId(), FakeDemodulator::kOtherTypeId);
	CHECK_EQUAL(after.Demodulator(2).band.center, 100e6);
	// The second start saves the same again
	CHECK_EQUAL(after.receiver.SaveState(), before.receiver.SaveState());
}

TEST(ReceiverStateHoldsTheTuningAndTheConverter)
{
	StateTester before;
	before.receiver.TuneSdr(739.55e6);
	before.receiver.SetConverter({Mixing::SdrPlusLo, 9750e6});
	before.Add();
	const modules::BasebandSettings slice{.capture = modules::BasebandCapture::Slice, .sliceWidth = 500'000};
	before.receiver.Recorder().SetSettings(slice);
	before.receiver.Recorder().SetCenter(10489.6e6, before.receiver.Converter());
	before.receiver.Select(before.receiver.Recorder());

	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	CHECK_NEAR(after.receiver.CenterFrequency(), 10489.55e6, 0.001);
	CHECK_NEAR(after.receiver.TunerFrequency(), 739.55e6, 0.001);
	CHECK((after.receiver.Converter() == dsp::Converter{Mixing::SdrPlusLo, 9750e6}));
	// Modules name files by the RF, but also note the converter
	CHECK_NEAR(after.Demodulator(0).band.center, 10489.55e6, 0.001);
	CHECK(after.Demodulator(0).converter == after.receiver.Converter());
	CHECK(after.receiver.Recorder().Settings() == slice);
	CHECK_NEAR(after.receiver.Recorder().GetBand().center, 10489.6e6, 0.001);
	CHECK(after.receiver.IsSelected(after.receiver.Recorder()));
}

TEST(ReceiverStateHoldsTheOffsetLock)
{
	StateTester before;
	CHECK(!before.receiver.HasOffsetLock());
	before.Add();
	before.receiver.SetOffsetLock(true);
	before.receiver.TuneSdr(433e6);
	before.receiver.MoveBand(before.Demodulator(0), 434.5e6);

	// Tuning the SDR to where it was moves nothing
	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	CHECK(after.receiver.HasOffsetLock());
	CHECK_EQUAL(after.receiver.CenterFrequency(), 433e6);
	CHECK_EQUAL(after.Demodulator(0).band.center, 434.5e6);
	CHECK_EQUAL(after.receiver.Recorder().GetBand().center, before.receiver.Recorder().GetBand().center);
	after.receiver.TuneSdr(434e6);
	CHECK_EQUAL(after.Demodulator(0).band.center, 435.5e6);

	StateTester without;
	CHECK(without.receiver.LoadState("{}").empty());
	CHECK(!without.receiver.HasOffsetLock());
}

TEST(ReceiverStateHoldsTheSettingsOfEveryDevice)
{
	StateTester before;
	before.Sdr().state = R"({"lna":8})";
	before.receiver.SelectSource(kUnplugged);
	before.Sdr().state = R"({"lna":16})";
	before.receiver.SelectSource(kSecond);
	before.receiver.SelectSource(kFirst);
	before.receiver.SelectSource(kSecond);
	// Not what it had when another one was active
	before.Sdr().state = R"({"lna":24})";

	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	CHECK(after.receiver.ActiveSource() == kSecond);
	CHECK_EQUAL(after.Sdr().state, R"({"lna":24})");
	CHECK(after.receiver.IsSelected(after.receiver.Source()));
	after.receiver.SelectSource(kFirst);
	CHECK_EQUAL(after.Sdr().state, R"({"lna":8})");
	after.receiver.SelectSource(kUnplugged);
	CHECK_EQUAL(after.Sdr().state, R"({"lna":16})");
	after.receiver.SelectSource(kSecond);
	CHECK_EQUAL(after.Sdr().state, R"({"lna":24})");
}

// The HackRF that was used last isn't plugged in today
TEST(ReceiverStateOfAMissingDeviceIsKept)
{
	StateTester before(kUnplugged);
	before.Sdr().state = R"({"lna":16})";
	before.receiver.TuneSdr(433e6);

	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	CHECK(after.receiver.ActiveSource() == kFirst);
	CHECK_EQUAL(after.Sdr().state, "{}");
	// Any SDR begins where the last one was
	CHECK_EQUAL(after.receiver.CenterFrequency(), 433e6);

	StateTester later;
	CHECK(later.receiver.LoadState(after.receiver.SaveState()).empty());
	later.receiver.SelectSource(kUnplugged);
	CHECK_EQUAL(later.Sdr().state, R"({"lna":16})");
}

TEST(ReceiverStateKeepsTheSdrWhileAFileIsPlayed)
{
	StateTester before;
	before.receiver.TuneSdr(433e6);
	before.receiver.SetConverter({Mixing::SdrMinusLo, 125e6});
	before.receiver.SelectSource(kPlayer);

	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	CHECK(after.receiver.ActiveSource() == kPlayer);
	after.receiver.SelectSource(kFirst);
	CHECK_EQUAL(after.receiver.TunerFrequency(), 433e6);
	CHECK_EQUAL(after.receiver.CenterFrequency(), 308e6);
}

TEST(ReceiverStateLosesOnlyWhatIsDamaged)
{
	StateTester tester;
	const std::vector<std::string> problems = tester.receiver.LoadState(R"({
		"version": 7,
		"fromTheFuture": {"a": [1, 2]},
		"activeSource": "rtlsdr",
		"activeDevice": "5",
		"sources": [{"type": "rtlsdr", "device": "5", "settings": {"gain": 3}}],
		"tunerFrequency": 200e6,
		"converter": {"mixing": "sideways", "loFrequency": 1e9},
		"demodulators": [
			{"type": "lrpt", "frequency": 137.1e6, "settings": {}},
			{"type": "radio", "number": 2, "frequency": 201e6, "settings": {"mode": "dab"}},
			{"type": "radio", "number": 2, "frequency": 202e6, "isSelected": true},
			{"type": "radio", "number": -5, "frequency": 203e6, "settings": {}}
		],
		"recorder": {"settings": 5}
	})");
	// The converter, the unknown demodulator, the unknown mode and the recorder
	CHECK_EQUAL(problems.size(), 4u);
	CHECK(tester.receiver.ActiveSource() == kFirst);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 200e6);
	CHECK((tester.receiver.Converter() == dsp::Converter{}));
	const auto radios = tester.receiver.Demodulators();
	CHECK_EQUAL(radios.size(), 3u);
	CHECK_EQUAL(radios[0]->Number(), 2);
	CHECK_EQUAL(radios[0]->AsTunable()->GetBand().center, 201e6);
	CHECK_EQUAL(radios[1]->Number(), 1);
	CHECK(tester.receiver.IsSelected(*radios[1]));
	CHECK_EQUAL(radios[2]->Number(), 3);
	// The newer version finds its source again
	CHECK(tester.receiver.SaveState().contains(R"("type":"rtlsdr","device":"5","settings":{"gain": 3})"));
}

TEST(ReceiverStateHoldsTheUsersConverters)
{
	StateTester before;
	before.receiver.ConverterPresets().Add({"Dish", {Mixing::LoMinusSdr, 5150e6}});
	before.receiver.ConverterPresets().Add({"\"HF\"", {Mixing::SdrMinusLo, 100e6}});
	StateTester after;
	CHECK(after.receiver.LoadState(before.receiver.SaveState()).empty());
	const std::span<const engine::ConverterPreset> presets = after.receiver.ConverterPresets().Own();
	CHECK_EQUAL(presets.size(), 2u);
	CHECK_EQUAL(presets[0].name, "Dish");
	CHECK((presets[0].converter == dsp::Converter{Mixing::LoMinusSdr, 5150e6}));
	CHECK_EQUAL(presets[1].name, "\"HF\"");
	CHECK_EQUAL(after.receiver.SaveState(), before.receiver.SaveState());

	// Those that come with ImSDR can't be changed
	engine::ConverterPresets& all = after.receiver.ConverterPresets();
	const std::string name = all.All()[1].name;
	all.Rename(1, "x");
	all.Remove(1);
	CHECK_EQUAL(all.All()[1].name, name);
	CHECK_EQUAL(after.receiver.SaveState(), before.receiver.SaveState());

	// One that can't be read doesn't take the others with it
	StateTester damaged;
	CHECK_EQUAL(damaged.receiver.LoadState(R"({"converterPresets": [
		{"name": "Sideways", "converter": {"mixing": "sideways"}},
		{"name": "High", "converter": {"mixing": "sdrPlusLo", "loFrequency": 1e300}}]})").size(), 1u);
	CHECK_EQUAL(damaged.receiver.ConverterPresets().Own().size(), 1u);
	CHECK_EQUAL(damaged.receiver.ConverterPresets().Own()[0].converter.loFrequency, 99'999'999'999.0);
}

TEST(ReceiverStateThatIsNoJsonChangesNothing)
{
	constexpr std::array<std::string_view, 6> kTexts = {
		"", "{", "[]", "null", R"({"demodulators": 5})", R"({"tunerFrequency": "high"})"};
	for (const std::string_view text : kTexts)
	{
		StateTester tester;
		tester.Add();
		CHECK_EQUAL(tester.receiver.LoadState(text).size(), 1u);
		CHECK(tester.receiver.ActiveSource() == kFirst);
		CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
		CHECK_EQUAL(tester.receiver.Demodulators().size(), 1u);
	}
	// Without anything in it, everything has its default
	StateTester tester;
	CHECK(tester.receiver.LoadState("{}").empty());
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
}

TEST(ReceiverStateLimitsItsFrequencies)
{
	StateTester tester;
	CHECK(tester.receiver.LoadState(R"({
		"tunerFrequency": 1e300,
		"converter": {"mixing": "sdrPlusLo", "loFrequency": 1e300},
		"demodulators": [
			{"type": "demodulator", "frequency": 1e300},
			{"type": "demodulator", "frequency": -1e300}
		],
		"recorder": {"sliceFrequency": 1e300}
	})").empty());
	CHECK_EQUAL(tester.receiver.TunerFrequency(), 6e9);
	constexpr double kHighest = 99'999'999'999;
	CHECK_EQUAL(tester.receiver.Converter().loFrequency, kHighest);
	CHECK_EQUAL(tester.Demodulator(0).band.center, kHighest);
	CHECK_EQUAL(tester.Demodulator(1).band.center, -kHighest);
	CHECK_EQUAL(tester.receiver.Recorder().GetBand().center, kHighest);
}
