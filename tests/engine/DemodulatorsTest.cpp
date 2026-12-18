// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"
#include "support/FakeDemodulator.hpp"
#include "support/FakeSource.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

using engine::Receiver;
using engine::SourceId;
using test::FakeDemodulator;
using test::FakeSource;
using Mixing = dsp::Converter::Mixing;

static const SourceId kSdr = {"fake", "1"};
static const SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};
constexpr double kHalfSpan = 4e6;

static modules::ModuleRegistry MakeKinds(std::set<FakeSource*>& sources)
{
	modules::ModuleRegistry registry = test::MakeSources(sources);
	registry.Add(FakeDemodulator::Type());
	registry.Add(FakeDemodulator::Type<FakeDemodulator::kOtherTypeId>());
	return registry;
}

// With an SDR at 100 MHz whose span is 8 MHz
struct DemodulatorsTester
{
	FakeSource& Sdr() { return dynamic_cast<FakeSource&>(receiver.Source()); }
	FakeDemodulator& Add() { return dynamic_cast<FakeDemodulator&>(*receiver.AddDemodulator("demodulator")); }

	std::set<FakeSource*> sources;
	const modules::ModuleRegistry registry = MakeKinds(sources);
	test::TestContext app;
	Receiver receiver{registry, app.context, kSdr};
};

TEST(DemodulatorsGetTheLowestFreeNumber)
{
	DemodulatorsTester tester;
	CHECK(tester.receiver.IsSelected(tester.receiver.Source()));
	FakeDemodulator& first = tester.Add();
	FakeDemodulator& second = tester.Add();
	FakeDemodulator& third = tester.Add();
	CHECK_EQUAL(first.Number(), 1);
	CHECK_EQUAL(second.Number(), 2);
	CHECK_EQUAL(third.Number(), 3);
	CHECK(tester.receiver.IsSelected(third));

	tester.receiver.RemoveDemodulator(second);
	CHECK(second.isClosing);
	CHECK(tester.receiver.IsSelected(third));
	// Its number is free at once, even if it takes its time
	FakeDemodulator& fourth = tester.Add();
	CHECK_EQUAL(fourth.Number(), 2);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 3u);
	CHECK(tester.receiver.AddDemodulator("nothing") == nullptr);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 3u);

	CHECK_EQUAL(FakeDemodulator::instanceCount, 4);
	tester.receiver.Update();
	CHECK_EQUAL(second.updateCount, 1);
	second.canClose = true;
	tester.receiver.Update();
	CHECK_EQUAL(FakeDemodulator::instanceCount, 3);

	tester.receiver.RemoveDemodulator(fourth);
	CHECK(tester.receiver.IsSelected(third));
	tester.receiver.RemoveDemodulator(third);
	tester.receiver.RemoveDemodulator(first);
	CHECK(tester.receiver.IsSelected(tester.receiver.Source()));
}

TEST(EveryKindOfDemodulatorIsNumberedOnItsOwn)
{
	DemodulatorsTester tester;
	FakeDemodulator& first = tester.Add();
	const modules::IDemodulator& other = *tester.receiver.AddDemodulator(FakeDemodulator::kOtherTypeId);
	CHECK_EQUAL(other.TypeId(), FakeDemodulator::kOtherTypeId);
	CHECK_EQUAL(other.Number(), 1);
	CHECK_EQUAL(tester.Add().Number(), 2);
	tester.receiver.RemoveDemodulator(first);
	CHECK_EQUAL(tester.Add().Number(), 1);
	CHECK_EQUAL(tester.receiver.AddDemodulator(FakeDemodulator::kOtherTypeId)->Number(), 2);
}

TEST(SelectionIsOneModule)
{
	DemodulatorsTester tester;
	CHECK(tester.receiver.IsSelected(tester.receiver.Source()));
	FakeDemodulator& first = tester.Add();
	FakeDemodulator& second = tester.Add();
	CHECK(tester.receiver.IsSelected(second));
	CHECK(!tester.receiver.IsSelected(tester.receiver.Source()));
	tester.receiver.Select(first);
	CHECK(tester.receiver.IsSelected(first));
	CHECK(!tester.receiver.IsSelected(second));
	CHECK(tester.receiver.SelectedDemodulator() == &first);
	tester.receiver.Select(tester.receiver.Source());
	CHECK(tester.receiver.IsSelected(tester.receiver.Source()));
	CHECK(tester.receiver.SelectedDemodulator() == nullptr);
	// Another source stays selected
	tester.receiver.SelectSource(kPlayer);
	CHECK(tester.receiver.IsSelected(tester.receiver.Source()));
	tester.receiver.Select(first);
	tester.receiver.RemoveDemodulator(first);
	CHECK(tester.receiver.IsSelected(second));
	// One that is closing can't be selected
	tester.receiver.Select(first);
	CHECK(tester.receiver.IsSelected(second));

	// The recorder stays selected, whatever happens to the others
	tester.receiver.Select(tester.receiver.Recorder());
	CHECK(&tester.receiver.Selected() == &tester.receiver.Recorder());
	CHECK(tester.receiver.SelectedDemodulator() == nullptr);
	CHECK(!tester.receiver.IsSelected(tester.receiver.Source()));
	tester.receiver.SelectSource(kSdr);
	tester.receiver.RemoveDemodulator(second);
	CHECK(tester.receiver.IsSelected(tester.receiver.Recorder()));
}

TEST(MovedBandsStopAtTheEdgeOfTheSpan)
{
	DemodulatorsTester tester;
	FakeDemodulator& demodulator = tester.Add();
	tester.receiver.MoveBand(demodulator, 100.5e6);
	CHECK_EQUAL(demodulator.band.center, 100.5e6);
	tester.receiver.MoveBand(demodulator, 120e6);
	CHECK_EQUAL(demodulator.band.Highest(), 100e6 + kHalfSpan);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 100e6);
	tester.receiver.MoveBand(demodulator, 80e6);
	CHECK_EQUAL(demodulator.band.Lowest(), 100e6 - kHalfSpan);
}

TEST(DraggedEdgesStopAtTheEdgeOfTheSpan)
{
	DemodulatorsTester tester;
	FakeDemodulator& demodulator = tester.Add();
	demodulator.band.lowEdge = -10e3;
	demodulator.band.highEdge = 10e3;
	tester.receiver.MoveBand(demodulator, 103.95e6);
	tester.receiver.SetBandEdge(demodulator, modules::BandEdge::High, 30e3);
	CHECK_EQUAL(demodulator.band.highEdge, 30e3);
	tester.receiver.SetBandEdge(demodulator, modules::BandEdge::High, 80e3);
	CHECK_EQUAL(demodulator.band.Highest(), 100e6 + kHalfSpan);
	// The centre stays, also over many frames of the drag
	for (int frame = 0; frame < 10; ++frame)
	{
		tester.receiver.Update();
		tester.receiver.SetBandEdge(demodulator, modules::BandEdge::High, 80e3);
	}
	CHECK_EQUAL(demodulator.band.center, 103.95e6);
	CHECK_EQUAL(demodulator.band.highEdge, 50e3);
	CHECK_EQUAL(demodulator.band.lowEdge, -10e3);

	// Where the other edge follows, that one stops too
	demodulator.hasMirroredEdges = true;
	tester.receiver.SetBandEdge(demodulator, modules::BandEdge::Low, -90e3);
	CHECK_EQUAL(demodulator.band.lowEdge, -50e3);
	CHECK_EQUAL(demodulator.band.highEdge, 50e3);
	tester.receiver.SetBandEdge(demodulator, modules::BandEdge::Low, -20e3);
	CHECK_EQUAL(demodulator.band.highEdge, 20e3);
	CHECK_EQUAL(demodulator.band.center, 103.95e6);

	// Also where the mouse is far beyond the widest edge
	demodulator.hasMirroredEdges = false;
	demodulator.widestEdge = 60e3;
	tester.receiver.SetBandEdge(demodulator, modules::BandEdge::High, 1e6);
	CHECK_EQUAL(demodulator.band.highEdge, 50e3);
	CHECK_EQUAL(demodulator.band.center, 103.95e6);
}

TEST(DemodulatorsStartInTheMiddleOfTheSpan)
{
	DemodulatorsTester tester;
	tester.receiver.TuneSdr(433e6);
	tester.receiver.SetConverter({Mixing::SdrPlusLo, 1e9});
	const FakeDemodulator& demodulator = tester.Add();
	CHECK_EQUAL(demodulator.band.center, 1433e6);
	CHECK(demodulator.converter == tester.receiver.Converter());
	CHECK(demodulator.input == &tester.Sdr().DspStream());

	// Without a file there is no span, and nothing that could move them
	tester.receiver.SelectSource(kPlayer);
	const FakeDemodulator& other = tester.Add();
	tester.receiver.Update();
	CHECK_EQUAL(other.band.center, 50e6);
	CHECK_EQUAL(demodulator.band.center, 1433e6);
	tester.receiver.TuneBand(*tester.receiver.Selected().AsTunable(), 60e6);
	CHECK_EQUAL(other.band.center, 50e6);
}

TEST(DemodulatorsFollowTheActiveSource)
{
	DemodulatorsTester tester;
	const dsp::Converter converter = {Mixing::SdrPlusLo, 50e6};
	tester.receiver.SetConverter(converter);
	const FakeDemodulator& demodulator = tester.Add();
	tester.receiver.SelectSource(kPlayer);
	CHECK(demodulator.input == &tester.receiver.Source().DspStream());
	// A file stores the RF
	CHECK_EQUAL(demodulator.band.center, 150e6);
	CHECK(demodulator.converter == dsp::Converter());
	tester.receiver.SelectSource(kSdr);
	CHECK(demodulator.input == &tester.receiver.Source().DspStream());
	CHECK_EQUAL(demodulator.band.center, 150e6);
	CHECK(demodulator.converter == converter);
}

TEST(BandsStayInsideTheSpan)
{
	DemodulatorsTester tester;
	FakeDemodulator& demodulator = tester.Add();
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 100e6);
	CHECK_EQUAL(demodulator.tuneCount, 1);

	// Another frequency of the SDR pushes them along
	tester.receiver.TuneSdr(110e6);
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 106.1e6);
	CHECK(demodulator.band.Lowest() == 110e6 - kHalfSpan);
	tester.receiver.TuneSdr(90e6);
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.Highest(), 90e6 + kHalfSpan);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 90e6);
	const int tuneCount = demodulator.tuneCount;
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.tuneCount, tuneCount);

	// A wider filter moves them inwards
	demodulator.band.lowEdge = -300;
	demodulator.band.highEdge = 1e6;
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 93e6);

	// So does a lower sample rate
	tester.Sdr().sampleRate = 4e6;
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 91e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 90e6);
	tester.Sdr().sampleRate = 8e6;

	// If it can't fit, only its centre stays inside
	demodulator.band.lowEdge = -5e6;
	demodulator.band.highEdge = 5e6;
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 91e6);
	tester.receiver.TuneSdr(80e6);
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 84e6);

	// Not every demodulator can be tuned
	demodulator.isTunable = false;
	tester.receiver.TuneSdr(200e6);
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 84e6);
}

TEST(TuningABandMovesTheSdrJustEnough)
{
	DemodulatorsTester tester;
	FakeDemodulator& demodulator = tester.Add();
	// Inside the span it stays where it is
	tester.receiver.TuneBand(demodulator, 103.9e6);
	CHECK_EQUAL(demodulator.band.center, 103.9e6);
	CHECK_EQUAL(tester.Sdr().tuneCount, 1);

	tester.receiver.TuneBand(demodulator, 104.5e6);
	CHECK_EQUAL(demodulator.band.center, 104.5e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 100.6e6);
	tester.receiver.TuneBand(demodulator, 90e6);
	CHECK_EQUAL(demodulator.band.center, 90e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 93.9e6);
	// There is nothing left for the rule to correct
	const int tuneCount = demodulator.tuneCount;
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.tuneCount, tuneCount);

	// At the ends of what the SDR can receive
	CHECK_EQUAL(tester.receiver.CenterRange(demodulator).lowest, -3e6 + 0.1e6);
	CHECK_EQUAL(tester.receiver.CenterRange(demodulator).highest, 6004e6 - 0.1e6);
	tester.receiver.TuneBand(demodulator, 7e9);
	CHECK_EQUAL(demodulator.band.center, 6003.9e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 6000e6);

	// Too wide for the span: the SDR follows its centre
	demodulator.band.lowEdge = -5e6;
	demodulator.band.highEdge = 5e6;
	tester.receiver.TuneBand(demodulator, 500e6);
	CHECK_EQUAL(demodulator.band.center, 500e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 504e6);
}

TEST(TuningABandStopsAtTheSpanWhileTheSdrIsLocked)
{
	DemodulatorsTester tester;
	FakeDemodulator& demodulator = tester.Add();
	demodulator.isRecordable = true;
	demodulator.needsSdrLock = true;
	tester.receiver.TuneBand(demodulator, 110e6);
	CHECK_EQUAL(tester.Sdr().lockHolder, "Demodulator");
	CHECK_EQUAL(demodulator.band.center, 103.9e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 100e6);
	CHECK_EQUAL(tester.receiver.CenterRange(demodulator).lowest, 96.1e6);
	CHECK_EQUAL(tester.receiver.CenterRange(demodulator).highest, 103.9e6);
}

TEST(AnotherConverterRelabelsTheBands)
{
	DemodulatorsTester tester;
	const FakeDemodulator& demodulator = tester.Add();
	tester.receiver.TuneBand(*tester.receiver.Selected().AsTunable(), 101e6);
	const auto check = [&](const dsp::Converter& converter, double expected)
	{
		tester.receiver.SetConverter(converter);
		CHECK_EQUAL(demodulator.band.center, expected);
		CHECK(demodulator.converter == converter);
		// It receives the same signal as before, so nothing has to move
		const int tuneCount = demodulator.tuneCount;
		tester.receiver.Update();
		CHECK_EQUAL(demodulator.tuneCount, tuneCount);
	};
	check({Mixing::SdrPlusLo, 9750e6}, 9851e6);
	check({Mixing::LoMinusSdr, 5150e6}, 5049e6);
	check({Mixing::SdrMinusLo, 50e6}, 51e6);
	check({}, 101e6);
}

// The recorder's slice follows the same rules as a radio
TEST(TheSliceStaysInsideTheSpan)
{
	DemodulatorsTester tester;
	Receiver& receiver = tester.receiver;
	modules::BasebandRecorder& recorder = receiver.Recorder();
	receiver.Update();
	CHECK_EQUAL(recorder.GetBand().center, 100e6);
	recorder.SetSettings({.capture = modules::BasebandCapture::Slice, .sliceWidth = 2'000'000});
	receiver.TuneBand(recorder, 102e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 100e6);
	receiver.TuneSdr(95e6);
	receiver.Update();
	CHECK_EQUAL(recorder.GetBand().center, 98e6);
	receiver.TuneBand(recorder, 99e6);
	CHECK_EQUAL(tester.Sdr().tunerFrequency, 96e6);
	CHECK_EQUAL(recorder.GetBand().center, 99e6);
	receiver.SetConverter({Mixing::SdrPlusLo, 9750e6});
	CHECK_EQUAL(recorder.GetBand().center, 9849e6);

	// While it doesn't show, it goes to the middle rather than to the edge
	recorder.SetSettings({});
	receiver.Update();
	CHECK_EQUAL(recorder.GetBand().center, 9849e6);
	receiver.TuneSdr(9900e6);
	receiver.Update();
	CHECK_EQUAL(recorder.GetBand().center, 9900e6);
	// It gets along with every converter meanwhile
	receiver.SetConverter({});
	CHECK_EQUAL(recorder.GetBand().center, 150e6);
	recorder.SetSettings({.capture = modules::BasebandCapture::Slice, .sliceWidth = 2'000'000});
	receiver.MoveBand(recorder, 151e6);
	CHECK_EQUAL(recorder.GetBand().center, 151e6);
}

TEST(ReceiverCountsTheLossesOfItsDemodulators)
{
	DemodulatorsTester tester;
	FakeDemodulator& first = tester.Add();
	FakeDemodulator& second = tester.Add();
	tester.Sdr().health = {.fill = 0.2f, .gaps = 1};
	first.health = {.fill = 0.1f, .gaps = 2};
	second.health = {.fill = 0.4f, .gaps = 3};
	CHECK_EQUAL(tester.receiver.BufferFill(), 0.4f);
	CHECK_EQUAL(tester.receiver.DroppedCount(), 6u);
	tester.Sdr().health.fill = 0.7f;
	CHECK_EQUAL(tester.receiver.BufferFill(), 0.7f);
}

TEST(DemodulatorsStayReadyWhenTheSourceStops)
{
	DemodulatorsTester tester;
	const FakeDemodulator& demodulator = tester.Add();
	tester.receiver.Start();
	// As if it was unplugged
	tester.Sdr().status = {.state = modules::SourceState::Stopped, .error = "The device was unplugged"};
	tester.receiver.Update();
	CHECK(!tester.receiver.IsRunning());
	CHECK(!demodulator.isClosing);
	CHECK(demodulator.input == &tester.Sdr().DspStream());
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 1u);
	tester.receiver.Start();
	CHECK(tester.receiver.IsRunning());
	CHECK(demodulator.input == &tester.Sdr().DspStream());
}

// For the dialog that says what the app still waits for
TEST(ReceiverTellsWhichRecordingsItFinishes)
{
	using State = modules::RecordingStatus::State;
	DemodulatorsTester tester;
	tester.Sdr().canClose = true;
	const auto add = [&tester](State state, const char* fileName) -> FakeDemodulator&
	{
		FakeDemodulator& demodulator = tester.Add();
		demodulator.isRecordable = true;
		demodulator.recording = {.state = state, .fileName = fileName};
		return demodulator;
	};
	FakeDemodulator& recording = add(State::Recording, "a");
	FakeDemodulator& removed = add(State::Finishing, "b");
	add(State::Armed, "c").canClose = true;
	add(State::Failed, "d").canClose = true;
	tester.Add().canClose = true;
	tester.receiver.RemoveDemodulator(removed);
	CHECK(!tester.receiver.IsClosing());
	CHECK(tester.receiver.FinishingRecordings().empty());

	tester.receiver.Close();
	CHECK(tester.receiver.IsClosing());
	const auto names = [&tester]
	{
		std::string names;
		for (const engine::FinishingRecording& finishing : tester.receiver.FinishingRecordings())
			names += finishing.status.fileName.View();
		return names;
	};
	CHECK_EQUAL(names(), "ab");
	CHECK_EQUAL(tester.receiver.FinishingRecordings()[0].label, "Demodulator");

	// What is done stays in the list
	removed.canClose = true;
	removed.recording.state = State::Off;
	tester.receiver.Update();
	CHECK_EQUAL(names(), "ab");
	CHECK(tester.receiver.FinishingRecordings()[1].status.state == State::Off);
	recording.canClose = true;
	CHECK(test::UpdateUntil(tester.receiver, [&] { return tester.receiver.IsClosed(); }));
	CHECK_EQUAL(names(), "ab");
}

TEST(ReceiverClosesItsDemodulators)
{
	DemodulatorsTester tester;
	FakeDemodulator& kept = tester.Add();
	FakeDemodulator& removed = tester.Add();
	tester.receiver.RemoveDemodulator(removed);
	tester.Sdr().canClose = true;
	tester.receiver.Close();
	CHECK(kept.isClosing);
	CHECK(tester.receiver.AddDemodulator("demodulator") == nullptr);
	tester.receiver.RemoveDemodulator(kept);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 1u);
	CHECK(test::UpdateUntil(tester.receiver, [&] { return tester.receiver.Recorder().IsClosed(); }));
	CHECK(!tester.receiver.IsClosed());
	kept.canClose = true;
	tester.receiver.Update();
	CHECK(!tester.receiver.IsClosed());
	removed.canClose = true;
	tester.receiver.Update();
	CHECK(tester.receiver.IsClosed());
}
