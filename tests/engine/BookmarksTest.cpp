// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptModule.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "support/FakeDemodulator.hpp"
#include "support/FakeSource.hpp"
#include "support/SmallRecording.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"

#include <set>
#include <string>

using engine::Bookmark;
using engine::BookmarkObstacle;
using engine::SourceId;
using modules::BasebandCapture;
using test::FakeDemodulator;
using test::FakeSource;
using Mixing = dsp::Converter::Mixing;

static const SourceId kSdr = {"fake", "1"};
static const SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

// An SDR with a span of 8 MHz around 100 MHz, and demodulators of 200 kHz
struct BookmarkTester
{
	BookmarkTester()
	{
		registry.Add(FakeDemodulator::Type());
		registry.Add(FakeDemodulator::Type<FakeDemodulator::kOtherTypeId>());
		registry.Add(modules::RadioModule::Type());
		registry.Add(modules::MetopAhrptModule::Type());
	}

	FakeSource& Sdr() { return dynamic_cast<FakeSource&>(receiver.Source()); }
	FakeDemodulator& Add(std::string_view typeId = FakeDemodulator::kTypeId)
	{
		return dynamic_cast<FakeDemodulator&>(*receiver.AddDemodulator(typeId));
	}

	// Of the selected module, moved to this frequency
	Bookmark BookmarkAt(double center) const
	{
		Bookmark bookmark = receiver.ProposeBookmark().value();
		bookmark.band.center = center;
		return bookmark;
	}

	std::set<FakeSource*> sources;
	modules::ModuleRegistry registry = test::MakeSources(sources);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kSdr};
};

TEST(BookmarkHoldsTheBandAndTheStateOfADemodulator)
{
	BookmarkTester tester;
	tester.receiver.SetConverter({Mixing::SdrPlusLo, 9750e6});
	FakeDemodulator& demodulator = tester.Add();
	demodulator.state = R"({"mode":"am"})";
	tester.receiver.MoveBand(demodulator, 9851e6);
	const Bookmark bookmark = tester.receiver.ProposeBookmark().value();
	CHECK(bookmark.kind == Bookmark::Kind::Demodulator);
	CHECK_EQUAL(bookmark.demodulatorType, FakeDemodulator::kTypeId);
	CHECK_EQUAL(bookmark.name, "Fake station");
	CHECK_EQUAL(bookmark.description, "Demodulator · FAKE");
	// RF, not what the tuner is set to
	CHECK_EQUAL(bookmark.band.center, 9851e6);
	CHECK_EQUAL(bookmark.band.lowEdge, -100e3);
	CHECK_EQUAL(bookmark.band.highEdge, 100e3);
	CHECK_EQUAL(bookmark.state, R"({"mode":"am"})");
}

TEST(BookmarkOfTheRecorderIsItsSliceOrBaseband)
{
	BookmarkTester tester;
	modules::BasebandRecorder& recorder = tester.receiver.Recorder();
	tester.receiver.Select(recorder);
	Bookmark bookmark = tester.receiver.ProposeBookmark().value();
	CHECK(bookmark.kind == Bookmark::Kind::Baseband);
	CHECK_EQUAL(bookmark.name, "100 MHz Baseband");
	CHECK_EQUAL(bookmark.description, "Baseband");
	CHECK_EQUAL(bookmark.band.center, 100e6);

	recorder.SetSettings({.capture = BasebandCapture::Slice, .sliceWidth = 500'000});
	recorder.SetCenter(101.5e6, tester.receiver.Converter());
	bookmark = tester.receiver.ProposeBookmark().value();
	CHECK(bookmark.kind == Bookmark::Kind::Slice);
	CHECK_EQUAL(bookmark.name, "101.5 MHz IQ");
	CHECK_EQUAL(bookmark.description, "IQ slice · 500k");
	CHECK_EQUAL(bookmark.band.center, 101.5e6);
	CHECK_EQUAL(bookmark.band.Width(), 500e3);
	CHECK(!bookmark.state.empty());
}

TEST(BookmarkOfTheSourceIsItsFrequency)
{
	BookmarkTester tester;
	tester.receiver.Select(tester.receiver.Source());
	const Bookmark bookmark = tester.BookmarkAt(433e6);
	CHECK(bookmark.kind == Bookmark::Kind::Baseband);
	FakeDemodulator& demodulator = tester.Add();

	CHECK(tester.receiver.ObstacleTo(bookmark) == BookmarkObstacle::None);
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 433e6);
	// It changes nothing else
	CHECK(tester.receiver.IsSelected(demodulator));

	// Without a file there is nothing to remember
	tester.receiver.SelectSource(kPlayer);
	tester.receiver.Select(tester.receiver.Source());
	CHECK(!tester.receiver.ProposeBookmark());
}

TEST(BookmarkGoesToTheSelectedDemodulator)
{
	BookmarkTester tester;
	FakeDemodulator& first = tester.Add();
	first.state = "first";
	const Bookmark bookmark = tester.BookmarkAt(102e6);
	FakeDemodulator& second = tester.Add();
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(second.band.center, 102e6);
	CHECK_EQUAL(second.state, "first");
	// Its label, volume and recording stay as they are
	CHECK(second.stateUse == modules::StateUse::Bookmark);
	CHECK_EQUAL(first.band.center, 100e6);
	// It lies inside the span, so the SDR stays
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
}

TEST(BookmarkGoesToTheDemodulatorUsedLast)
{
	BookmarkTester tester;
	FakeDemodulator& first = tester.Add();
	const Bookmark bookmark = tester.BookmarkAt(102e6);
	FakeDemodulator& second = tester.Add();
	FakeDemodulator& other = tester.Add(FakeDemodulator::kOtherTypeId);
	tester.receiver.Select(first);
	// Of another kind, or no demodulator at all
	tester.receiver.Select(other);
	tester.receiver.Select(tester.receiver.Source());
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(first.band.center, 102e6);
	CHECK(tester.receiver.IsSelected(first));
	CHECK_EQUAL(second.band.center, 100e6);
	CHECK_EQUAL(other.band.center, 100e6);

	// Once that one is gone, the one before it
	tester.receiver.RemoveDemodulator(first);
	tester.receiver.Select(other);
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(second.band.center, 102e6);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 2u);
}

TEST(BookmarkAddsTheDemodulatorThatIsMissing)
{
	BookmarkTester tester;
	FakeDemodulator& removed = tester.Add();
	removed.state = "state";
	const Bookmark bookmark = tester.BookmarkAt(102e6);
	tester.receiver.RemoveDemodulator(removed);
	tester.Add(FakeDemodulator::kOtherTypeId);
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 2u);
	const FakeDemodulator& added = dynamic_cast<FakeDemodulator&>(*tester.receiver.Demodulators()[1]);
	CHECK_EQUAL(added.TypeId(), FakeDemodulator::kTypeId);
	CHECK_EQUAL(added.band.center, 102e6);
	CHECK_EQUAL(added.state, "state");
	CHECK(added.input == &tester.Sdr().DspStream());
	CHECK(tester.receiver.IsSelected(added));
}

TEST(BookmarkOfAnUnknownDemodulatorDoesNothing)
{
	BookmarkTester tester;
	tester.Add();
	Bookmark bookmark = tester.BookmarkAt(102e6);
	bookmark.demodulatorType = "from a later version";
	CHECK(tester.receiver.ObstacleTo(bookmark) == BookmarkObstacle::UnknownType);
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 1u);
	CHECK_EQUAL(dynamic_cast<FakeDemodulator&>(*tester.receiver.Demodulators()[0]).band.center, 100e6);
}

TEST(BookmarkSwitchesTheRecorderToItsSlice)
{
	BookmarkTester tester;
	modules::BasebandRecorder& recorder = tester.receiver.Recorder();
	recorder.SetSettings({.capture = BasebandCapture::Slice, .sliceWidth = 2'000'000, .recordingName = "old"});
	tester.receiver.Select(recorder);
	const Bookmark bookmark = tester.BookmarkAt(101e6);

	recorder.SetSettings({.capture = BasebandCapture::Full, .sliceWidth = 500'000, .recordingName = "new"});
	tester.Add();
	tester.receiver.Apply(bookmark);
	CHECK(recorder.Settings().capture == BasebandCapture::Slice);
	CHECK_EQUAL(recorder.Settings().sliceWidth, 2'000'000);
	CHECK_EQUAL(recorder.Settings().recordingName, "new");
	CHECK_EQUAL(recorder.GetBand().center, 101e6);
	CHECK(tester.receiver.IsSelected(recorder));
}

TEST(BookmarkOutsideTheSpanMovesTheSdrJustEnough)
{
	BookmarkTester tester;
	FakeDemodulator& demodulator = tester.Add();
	const Bookmark bookmark = tester.BookmarkAt(110e6);
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(demodulator.band.center, 110e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 106.1e6);
}

TEST(BookmarkTakesEverythingAlongWithTheOffsetLock)
{
	BookmarkTester tester;
	tester.receiver.SetOffsetLock(true);
	const Bookmark baseband = tester.BookmarkAt(120e6);
	const FakeDemodulator& waiting = tester.Add(FakeDemodulator::kOtherTypeId);
	FakeDemodulator& used = tester.Add();
	tester.receiver.MoveBand(used, 101e6);
	const auto check = [&](double sdr, double expectedWaiting, double expectedUsed)
	{
		tester.receiver.Update();
		CHECK_EQUAL(tester.receiver.CenterFrequency(), sdr);
		CHECK_EQUAL(waiting.band.center, expectedWaiting);
		CHECK_EQUAL(used.band.center, expectedUsed);
	};
	// Inside the span and outside
	tester.receiver.Apply(tester.BookmarkAt(103e6));
	check(102e6, 102e6, 103e6);
	tester.receiver.Apply(tester.BookmarkAt(110e6));
	check(109e6, 109e6, 110e6);
	// That of the SDR takes both along too
	tester.receiver.Apply(baseband);
	check(120e6, 120e6, 121e6);
	// Without the lock, only the radio moves
	tester.receiver.SetOffsetLock(false);
	tester.receiver.Apply(tester.BookmarkAt(118e6));
	check(120e6, 120e6, 118e6);
}

TEST(OffsetLockLeavesTheSdrToABandThatIsNew)
{
	BookmarkTester tester;
	tester.receiver.SetOffsetLock(true);
	modules::BasebandRecorder& recorder = tester.receiver.Recorder();
	recorder.SetSettings({.capture = BasebandCapture::Slice, .sliceWidth = 500'000});
	tester.receiver.Select(recorder);
	const Bookmark slice = tester.BookmarkAt(101e6);
	recorder.SetSettings({.capture = BasebandCapture::Full});
	FakeDemodulator& removed = tester.Add();
	const Bookmark bookmark = tester.BookmarkAt(103e6);
	tester.receiver.RemoveDemodulator(removed);

	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(tester.receiver.Demodulators().size(), 1u);
	CHECK_EQUAL(tester.receiver.SelectedDemodulator()->AsTunable()->GetBand().center, 103e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
	CHECK_EQUAL(tester.receiver.TakeTunedBand().value_or(modules::Band()).center, 103e6);
	tester.receiver.Apply(slice);
	CHECK_EQUAL(recorder.GetBand().center, 101e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
	// Now it is there
	tester.receiver.Apply(tester.BookmarkAt(105e6));
	CHECK_EQUAL(recorder.GetBand().center, 105e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 104e6);
}

TEST(BookmarkOfAWiderBandMovesTheSdrFurther)
{
	BookmarkTester tester;
	tester.receiver.SetOffsetLock(true);
	modules::BasebandRecorder& recorder = tester.receiver.Recorder();
	tester.receiver.Select(recorder);
	recorder.SetSettings({.capture = BasebandCapture::Slice, .sliceWidth = 4'000'000});
	const Bookmark wide = tester.BookmarkAt(110e6);
	recorder.SetSettings({.capture = BasebandCapture::Slice, .sliceWidth = 500'000});
	tester.receiver.MoveBand(recorder, 103.75e6);
	// At its old distance of 3.75 MHz it wouldn't fit into the 4 MHz up to the edge
	tester.receiver.Apply(wide);
	CHECK_EQUAL(recorder.GetBand().center, 110e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 108e6);
}

TEST(BookmarkHasToFitIntoTheRangeOfTheSdr)
{
	BookmarkTester tester;
	// The span reaches from 46 to 304 MHz at most
	tester.Sdr().tunerRange = {50e6, 300e6};
	FakeDemodulator& demodulator = tester.Add();
	const auto obstacleAt = [&tester](double center)
	{
		return tester.receiver.ObstacleTo(tester.BookmarkAt(center));
	};
	CHECK(obstacleAt(303.9e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(303.95e6) == BookmarkObstacle::OutOfRange);
	CHECK(obstacleAt(46.1e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(46.05e6) == BookmarkObstacle::OutOfRange);
	tester.receiver.Apply(tester.BookmarkAt(303.95e6));
	CHECK_EQUAL(demodulator.band.center, 100e6);

	// With a converter, the range is elsewhere
	const Bookmark bookmark = tester.BookmarkAt(103e6);
	tester.receiver.SetConverter({Mixing::SdrPlusLo, 9750e6});
	CHECK(tester.receiver.ObstacleTo(bookmark) == BookmarkObstacle::OutOfRange);

	// A Baseband bookmark's band is the whole span, as wide as it is now
	tester.receiver.SetConverter({});
	tester.receiver.Select(tester.receiver.Source());
	CHECK(obstacleAt(300e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(300.1e6) == BookmarkObstacle::OutOfRange);
}

TEST(BookmarksInsideAFileCanBeApplied)
{
	BookmarkTester tester;
	FakeDemodulator& demodulator = tester.Add();
	const Bookmark inside = tester.BookmarkAt(98.2e6);
	const Bookmark outside = tester.BookmarkAt(98.45e6);
	tester.receiver.Select(tester.receiver.Source());
	const Bookmark baseband = tester.receiver.ProposeBookmark().value();
	tester.receiver.SelectSource(kPlayer);
	CHECK(tester.receiver.ObstacleTo(inside) == BookmarkObstacle::NoFile);
	CHECK(tester.receiver.ObstacleTo(baseband) == BookmarkObstacle::NoFile);

	// From 97.5 to 98.5 MHz
	const test::TemporaryFolder folder;
	tester.receiver.OpenFile(kPlayer, test::WriteRecording(folder, "a"));
	CHECK(tester.receiver.ObstacleTo(outside) == BookmarkObstacle::OutsideFile);
	CHECK(tester.receiver.ObstacleTo(inside) == BookmarkObstacle::None);
	tester.receiver.Apply(outside);
	CHECK_EQUAL(demodulator.band.center, 100e6);
	tester.receiver.Apply(inside);
	CHECK_EQUAL(demodulator.band.center, 98.2e6);
	// Not even that of the file itself
	tester.receiver.Select(tester.receiver.Source());
	CHECK(tester.receiver.ObstacleTo(tester.receiver.ProposeBookmark().value()) == BookmarkObstacle::FileCannotTune);
	CHECK(tester.receiver.ObstacleTo(baseband) == BookmarkObstacle::FileCannotTune);
}

TEST(LockedSdrAllowsOnlyDemodulatorsInsideTheSpan)
{
	BookmarkTester tester;
	modules::BasebandRecorder& recorder = tester.receiver.Recorder();
	recorder.SetSettings({.capture = BasebandCapture::Slice});
	tester.receiver.Select(recorder);
	const Bookmark slice = tester.BookmarkAt(101e6);
	tester.receiver.Select(tester.receiver.Source());
	const Bookmark baseband = tester.receiver.ProposeBookmark().value();
	FakeDemodulator& demodulator = tester.Add();
	const Bookmark inside = tester.BookmarkAt(102e6);
	const Bookmark outside = tester.BookmarkAt(110e6);

	// Whichever module holds the lock
	demodulator.isRecordable = true;
	demodulator.needsSdrLock = true;
	CHECK(tester.receiver.ObstacleTo(inside) == BookmarkObstacle::None);
	CHECK(tester.receiver.ObstacleTo(slice) == BookmarkObstacle::SdrLocked);
	// Not even where the SDR is already
	CHECK(tester.receiver.ObstacleTo(baseband) == BookmarkObstacle::SdrLocked);
	tester.receiver.Update();
	CHECK(tester.receiver.ObstacleTo(outside) == BookmarkObstacle::OutsideLockedSpan);
	tester.receiver.Apply(inside);
	CHECK_EQUAL(demodulator.band.center, 102e6);
	tester.receiver.Apply(outside);
	tester.receiver.Apply(slice);
	CHECK_EQUAL(demodulator.band.center, 102e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
	CHECK(tester.receiver.IsSelected(demodulator));
}

TEST(LockedDemodulatorTakesNoBookmark)
{
	BookmarkTester tester;
	FakeDemodulator& other = tester.Add(FakeDemodulator::kOtherTypeId);
	const Bookmark forOther = tester.BookmarkAt(101e6);
	FakeDemodulator& demodulator = tester.Add();
	const Bookmark bookmark = tester.BookmarkAt(102e6);
	demodulator.isRecordable = true;
	demodulator.needsSdrLock = true;
	demodulator.canTune = false;
	tester.receiver.Update();
	CHECK(tester.receiver.ObstacleTo(bookmark) == BookmarkObstacle::SdrLocked);
	CHECK(tester.receiver.ObstacleTo(forOther) == BookmarkObstacle::None);
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(demodulator.band.center, 100e6);
	CHECK(!demodulator.stateUse.has_value());
	tester.receiver.Apply(forOther);
	CHECK_EQUAL(other.band.center, 101e6);
}

// The band of a satellite's signal, of which the ends may be cut off
TEST(BookmarkNeedsOnlyThePartOfItsBandThatMatters)
{
	BookmarkTester tester;
	FakeDemodulator& demodulator = tester.Add();
	demodulator.band = {.center = 100e6, .lowEdge = -1.87e6, .highEdge = 1.87e6, .neededReach = 1.1e6};
	const auto obstacleAt = [&tester](double center)
	{
		return tester.receiver.ObstacleTo(tester.BookmarkAt(center));
	};
	// The span reaches from 46 to 304 MHz at most
	tester.Sdr().tunerRange = {50e6, 300e6};
	CHECK(obstacleAt(302.9e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(302.95e6) == BookmarkObstacle::OutOfRange);
	CHECK(obstacleAt(47.1e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(47.05e6) == BookmarkObstacle::OutOfRange);
	tester.receiver.Apply(tester.BookmarkAt(302.9e6));
	CHECK_EQUAL(demodulator.band.center, 302.9e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 300e6);

	tester.receiver.TuneSdr(100e6);
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 102.9e6);
	FakeDemodulator& recording = tester.Add(FakeDemodulator::kOtherTypeId);
	recording.isRecordable = true;
	recording.needsSdrLock = true;
	tester.receiver.Update();
	tester.receiver.Select(demodulator);
	CHECK(obstacleAt(97.1e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(97.05e6) == BookmarkObstacle::OutsideLockedSpan);
	recording.needsSdrLock = false;
	tester.receiver.Update();

	// From 96.8 to 99.2 MHz
	const test::TemporaryFolder folder;
	tester.receiver.OpenFile(kPlayer, test::WriteRecording(folder, "satellite", 2.4e6));
	CHECK(obstacleAt(98.1e6) == BookmarkObstacle::None);
	CHECK(obstacleAt(98.15e6) == BookmarkObstacle::OutsideFile);
	tester.receiver.Apply(tester.BookmarkAt(97.9e6));
	CHECK_EQUAL(demodulator.band.center, 97.9e6);
	tester.receiver.Update();
	CHECK_EQUAL(demodulator.band.center, 97.9e6);
}

TEST(BookmarkAddsASatelliteDecoder)
{
	BookmarkTester tester;
	tester.Sdr().sampleRate = 2.4e6;
	modules::IDemodulator& removed = *tester.receiver.AddDemodulator(modules::MetopAhrptModule::kTypeId);
	const Bookmark bookmark = tester.BookmarkAt(1'701.3e6);
	CHECK_EQUAL(bookmark.description, "MetOp AHRPT");
	tester.receiver.RemoveDemodulator(removed);
	tester.receiver.TuneSdr(1'701.35e6);
	tester.receiver.Apply(bookmark);
	const modules::IDemodulator* const added = tester.receiver.SelectedDemodulator();
	CHECK(added != nullptr && added->TypeId() == modules::MetopAhrptModule::kTypeId);
	CHECK_EQUAL(tester.receiver.ProposeBookmark().value_or(Bookmark()).band.center, 1'701.3e6);
	// The signal's ends are outside, but that isn't a reason to move the SDR
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 1'701.35e6);
}

TEST(SatelliteDecoderLocksTheSdrFromRecOn)
{
	BookmarkTester tester;
	modules::IDemodulator& decoder = *tester.receiver.AddDemodulator(modules::MetopAhrptModule::kTypeId);
	const Bookmark bookmark = tester.BookmarkAt(101e6);
	decoder.AsRecordable()->SetRecording(true);
	tester.receiver.Update();
	CHECK_EQUAL(tester.receiver.LockHolder(), "");
	tester.Sdr().dspProducer.BeginRun({.sampleRate = 8e6, .maxBlockSamples = 1000});
	CHECK_EQUAL(tester.receiver.LockHolder(), "MetOp AHRPT");
	CHECK(tester.receiver.ObstacleTo(bookmark) == BookmarkObstacle::SdrLocked);
	tester.receiver.TuneSdr(200e6);
	tester.receiver.TuneBand(*decoder.AsTunable(), 102e6);
	tester.receiver.Update();
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
	CHECK_EQUAL(decoder.AsTunable()->GetBand().center, 100e6);
	decoder.AsRecordable()->SetRecording(false);
	tester.receiver.TuneBand(*decoder.AsTunable(), 102e6);
	CHECK_EQUAL(decoder.AsTunable()->GetBand().center, 102e6);
	tester.Sdr().dspProducer.EndRun();
}

TEST(BookmarksDoNothingWhileTheReceiverCloses)
{
	BookmarkTester tester;
	FakeDemodulator& demodulator = tester.Add();
	const Bookmark bookmark = tester.BookmarkAt(102e6);
	tester.receiver.Close();
	tester.receiver.Apply(bookmark);
	CHECK_EQUAL(demodulator.band.center, 100e6);
}
