// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/FakeSource.hpp"
#include "support/SmallRecording.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <chrono>
#include <functional>
#include <random>
#include <set>
#include <thread>

using namespace std::chrono_literals;
using engine::Receiver;
using engine::SourceId;
using modules::SourceState;
using test::FakeSource;

static const SourceId kFirst = {"fake", "1"};
static const SourceId kSecond = {"fake", "2"};
static const SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

struct ReceiverTester
{
	FakeSource& Active(Receiver& receiver) const { return dynamic_cast<FakeSource&>(receiver.Source()); }

	std::set<FakeSource*> fakes; // all that exist
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	test::TestContext app;

	ReceiverTester() { registry.Add(modules::RadioModule::Type()); }
};

TEST(ReceiverStartsWithTheGivenSource)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kSecond);
	CHECK(receiver.ActiveSource() == kSecond);
	CHECK_EQUAL(tester.Active(receiver).deviceId, "2");
	CHECK(!receiver.IsRunning());
}

TEST(ReceiverRefusesAnUnknownSource)
{
	ReceiverTester tester;
	bool hasThrown = false;
	try
	{
		Receiver receiver(tester.registry, tester.app.context, {"nothing", ""});
	}
	catch (const std::invalid_argument&)
	{
		hasThrown = true;
	}
	CHECK(hasThrown);

	Receiver receiver(tester.registry, tester.app.context, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.SelectSource({"nothing", ""});
	CHECK(receiver.ActiveSource() == kFirst);
	CHECK(!first.isClosing);
}

TEST(ReceiverSwitchesTheSource)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.Start();
	CHECK(receiver.IsRunning());

	receiver.SelectSource(kSecond);
	CHECK(receiver.ActiveSource() == kSecond);
	CHECK(!receiver.IsRunning());
	CHECK(first.isClosing);

	// It may take its time, and needs updates for it
	receiver.Update();
	receiver.Update();
	CHECK_EQUAL(first.updateCount, 2);
	CHECK_EQUAL(tester.fakes.size(), 2u);
	first.canClose = true;
	receiver.Update();
	CHECK_EQUAL(tester.fakes.size(), 1u);
	CHECK(tester.fakes.contains(&tester.Active(receiver)));
}

TEST(ReceiverDoesNothingIfTheSourceIsAlreadyActive)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	receiver.Start();
	receiver.SelectSource(kFirst);
	CHECK(receiver.IsRunning());
	CHECK_EQUAL(tester.fakes.size(), 1u);
}

TEST(ReceiverKeepsTheSettingsOfEveryDevice)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	tester.Active(receiver).state = "first";
	receiver.SelectSource(kSecond);
	CHECK_EQUAL(tester.Active(receiver).state, "{}");
	tester.Active(receiver).state = "second";
	receiver.SelectSource(kFirst);
	CHECK_EQUAL(tester.Active(receiver).state, "first");
	tester.Active(receiver).state = "changed";
	receiver.SelectSource(kSecond);
	CHECK_EQUAL(tester.Active(receiver).state, "second");
	receiver.SelectSource(kFirst);
	CHECK_EQUAL(tester.Active(receiver).state, "changed");
}

TEST(ReceiverStartsAfterTheSourceHasStopped)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	FakeSource& source = tester.Active(receiver);
	receiver.Start();
	receiver.Stop();
	CHECK(!receiver.IsRunning());
	receiver.Start();
	CHECK(receiver.IsRunning());
	receiver.Update();
	CHECK(source.status.state == SourceState::Stopping);
	source.status.state = SourceState::Stopped;
	receiver.Update();
	CHECK(source.status.state == SourceState::Running);

	// A second press in the meantime takes the start back
	receiver.Stop();
	receiver.Start();
	receiver.Stop();
	CHECK(!receiver.IsRunning());
	source.status.state = SourceState::Stopped;
	receiver.Update();
	CHECK(source.status.state == SourceState::Stopped);

	// So does switching
	receiver.Start();
	receiver.Stop();
	receiver.Start();
	receiver.SelectSource(kSecond);
	CHECK(!receiver.IsRunning());
	receiver.Update();
	CHECK(tester.Active(receiver).status.state == SourceState::Stopped);

	// It was unplugged while it stopped
	FakeSource& second = tester.Active(receiver);
	receiver.Start();
	receiver.Stop();
	receiver.Start();
	second.status.state = SourceState::Unavailable;
	receiver.Update();
	CHECK(!receiver.IsRunning());
}

TEST(ReceiverSumsUpTheHealth)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	tester.Active(receiver).health = {.fill = 0.25f, .gaps = 3};
	tester.Active(receiver).status.hardwareGaps = 4;
	CHECK_EQUAL(receiver.BufferFill(), 0.25f);
	CHECK_EQUAL(receiver.DroppedCount(), 7u);
}

// A source with a low rate, and a recorder that writes to a fake disk
struct RecordingReceiverTester : ReceiverTester
{
	static constexpr int kBlockSamples = 1000;

	RecordingReceiverTester() { app.context.openRecordingFile = test::OpenFakeRecordingFile; }

	void Begin(Receiver& receiver)
	{
		Active(receiver).recordStreamInfo.sampleRate = 1000;
		Active(receiver).BeginRecordRun();
	}
	// When the recorder's queue has room for it
	static void SendBlock(FakeSource& source)
	{
		while (!source.PublishRecordBlock({}, std::vector<std::byte>(2 * kBlockSamples)))
			std::this_thread::sleep_for(1ms);
	}

	test::FakeRecordingDiskScope disk;
};

TEST(ReceiverRecordsTheActiveSource)
{
	using State = modules::RecordingStatus::State;
	RecordingReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	modules::BasebandRecorder& recorder = receiver.Recorder();
	FakeSource& first = tester.Active(receiver);
	recorder.SetRecording(true);
	tester.Begin(receiver);
	tester.SendBlock(first);
	CHECK(test::UpdateUntil(receiver, [&] { return recorder.GetRecordingStatus().state == State::Recording; }));

	// Another source ends it, and is then the one to record
	receiver.SelectSource(kSecond);
	CHECK(test::UpdateUntil(receiver, [&] { return recorder.GetRecordingStatus().state == State::Off; }));
	CHECK_EQUAL(tester.disk->finishCount, 1);
	first.EndRecordRun();
	FakeSource& second = tester.Active(receiver);
	tester.Begin(receiver);
	recorder.SetRecording(true);
	// Connected once the recorder's thread has let go of the first source
	CHECK(test::UpdateUntil(receiver, [&]
	{
		tester.SendBlock(second);
		return tester.disk->openCount == 2 && recorder.GetRecordingStatus().state == State::Recording;
	}));

	// The receiver isn't closed before the file is finished
	tester.disk->isHeld = true;
	tester.SendBlock(second);
	first.canClose = true;
	second.canClose = true;
	receiver.Close();
	for (int i = 0; i < 20; ++i)
	{
		receiver.Update();
		std::this_thread::sleep_for(1ms);
	}
	CHECK(!receiver.IsClosed());
	tester.disk->isHeld = false;
	CHECK(test::UpdateUntil(receiver, [&] { return receiver.IsClosed(); }));
	CHECK_EQUAL(tester.disk->finishCount, 2);
	second.EndRecordRun();
}

TEST(ReceiverCountsWhatTheRecorderLoses)
{
	RecordingReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	receiver.Recorder().SetRecording(true);
	tester.Begin(receiver);
	tester.disk->isHeld = true;
	FakeSource& source = tester.Active(receiver);
	// Until the writer's buffer is full. On a busy machine, blocks are lost in the recorder's queue before that.
	CHECK(test::UpdateUntil(receiver, [&]
	{
		tester.SendBlock(source);
		return receiver.DroppedCount() > 0 && receiver.BufferFill() > 0.5f;
	}));
	CHECK_EQUAL(receiver.DroppedCount(), receiver.Recorder().Health().gaps);
	tester.disk->isHeld = false;
	source.EndRecordRun();
}

// The centre frequencies of the blocks that have arrived
static std::vector<double> ReadBlocks(dsp::StreamReader& reader)
{
	std::vector<double> frequencies;
	for (;;)
	{
		const dsp::StreamItem item = reader.TryRead();
		if (item.kind == dsp::StreamItem::Kind::Nothing)
			return frequencies;
		if (item.kind == dsp::StreamItem::Kind::Block)
			frequencies.push_back(item.block->Info().centerFrequency);
	}
}

TEST(ReceiverShowsTheActiveSourceInTheSpectrum)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	const auto reader = base::MakeRef<dsp::StreamReader>(100ms);
	receiver.ConnectSpectrum(reader);
	FakeSource& first = tester.Active(receiver);
	first.PlayBlock(1);
	CHECK(ReadBlocks(*reader) == std::vector<double>({1}));

	first.PlayBlock(2);
	receiver.SelectSource(kSecond);
	first.PlayBlock(3);
	tester.Active(receiver).PlayBlock(4);
	CHECK(ReadBlocks(*reader) == std::vector<double>({2, 4}));

	const auto otherReader = base::MakeRef<dsp::StreamReader>(100ms);
	receiver.ConnectSpectrum(otherReader);
	tester.Active(receiver).PlayBlock(5);
	CHECK(ReadBlocks(*reader).empty());
	CHECK(ReadBlocks(*otherReader) == std::vector<double>({5}));
}

TEST(ReceiverClosesAllSources)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.SelectSource(kSecond);
	FakeSource& second = tester.Active(receiver);
	CHECK(!receiver.IsClosed());

	receiver.Close();
	CHECK(test::UpdateUntil(receiver, [&] { return receiver.Recorder().IsClosed(); }));
	CHECK(!receiver.IsClosed());
	first.canClose = true;
	receiver.Update();
	CHECK(!receiver.IsClosed());

	// Too late for anything else
	receiver.Start();
	receiver.SelectSource(kFirst);
	receiver.OpenFile(kPlayer, "file");
	CHECK(receiver.ActiveSource() == kSecond);
	CHECK(second.status.state == SourceState::Stopped);

	second.canClose = true;
	receiver.Update();
	CHECK(receiver.IsClosed());
}

TEST(ReceiverWaitsForTheSourcesThatWereActiveBefore)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.SelectSource(kSecond);
	tester.Active(receiver).canClose = true;
	receiver.Close();
	CHECK(test::UpdateUntil(receiver, [&] { return receiver.Recorder().IsClosed(); }));
	CHECK(!receiver.IsClosed());
	first.canClose = true;
	receiver.Update();
	CHECK(receiver.IsClosed());
}

TEST(ReceiverOpensFiles)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path file = test::WriteRecording(folder, "a");
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	CHECK(receiver.OpenFile(kPlayer, file).has_value());
	CHECK(receiver.ActiveSource() == kPlayer);
	CHECK(receiver.Source().AsFileSource()->File() == file);
	CHECK(receiver.Source().GetStatus().state == SourceState::Stopped);
	CHECK_EQUAL(receiver.Source().CenterFrequency(), 98e6);

	// A start that still waits is meant for the old file
	receiver.Start();
	receiver.Stop();
	receiver.Start();
	CHECK(receiver.IsRunning());
	receiver.OpenFile(kPlayer, file);
	CHECK(!receiver.IsRunning());
	CHECK(test::UpdateUntil(
		receiver, [&] { return receiver.Source().GetStatus().state == SourceState::Stopped; }));
	receiver.Update();
	CHECK(!receiver.IsRunning());

	// Nothing else gets the file
	receiver.OpenFile({"nothing", ""}, "other");
	CHECK(receiver.Source().AsFileSource()->File() == file);
	receiver.OpenFile(kFirst, "other");
	CHECK(receiver.ActiveSource() == kFirst);
	receiver.SelectSource(kPlayer);
	CHECK(receiver.Source().AsFileSource()->File() == file);
	receiver.Close();
	receiver.OpenFile(kPlayer, test::WriteRecording(folder, "b"));
	CHECK(receiver.Source().AsFileSource()->File() == file);
}

TEST(RefusedFileChangesNothing)
{
	using State = modules::RecordingStatus::State;
	const test::TemporaryFolder folder;
	const std::filesystem::path refused = folder.Write("a.ziq", "0123");
	const std::filesystem::path missing = folder.Path() / "missing.cs8";
	RecordingReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	const modules::BasebandRecorder& recorder = receiver.Recorder();
	const auto checkRefused = [&]
	{
		const std::expected<void, std::string> opened = receiver.OpenFile(kPlayer, refused);
		CHECK(!opened);
		CHECK(opened.error().starts_with("ImSDR doesn't play .ziq files."));
		CHECK_EQUAL(receiver.OpenFile(kPlayer, missing).error(), "The file can't be opened.");
		receiver.Update();
	};

	// Not the SDR, which goes on receiving
	const modules::IIqSource* const sdr = &receiver.Source();
	receiver.Start();
	CHECK(receiver.IsRunning());
	checkRefused();
	CHECK(&receiver.Source() == sdr);
	CHECK(receiver.IsRunning());

	// And neither a file that is being played nor what is recorded from it
	const std::filesystem::path file = test::WriteRecording(folder, "a");
	CHECK(receiver.OpenFile(kPlayer, file).has_value());
	receiver.Recorder().SetRecording(true);
	receiver.Start();
	CHECK(test::UpdateUntil(receiver, [&] { return recorder.GetRecordingStatus().state == State::Recording; }));
	checkRefused();
	CHECK(receiver.Source().AsFileSource()->File() == file);
	CHECK(receiver.IsRunning());
	const uint64_t bytes = recorder.GetRecordingStatus().bytes;
	CHECK(test::UpdateUntil(receiver, [&] { return recorder.GetRecordingStatus().bytes > bytes; }));
	CHECK(recorder.GetRecordingStatus().state == State::Recording);
	CHECK_EQUAL(tester.disk->finishCount, 0);
}

using Mixing = dsp::Converter::Mixing;

TEST(ReceiverMovesTheRadiosIntoTheSpanOfAFile)
{
	const test::TemporaryFolder folder;
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	modules::ITunable& radio = *receiver.AddDemodulator(modules::RadioModule::kTypeId)->AsTunable();
	receiver.TuneBand(radio, 103e6);
	receiver.OpenFile(kPlayer, test::WriteRecording(folder, "a"));
	receiver.Update();
	CHECK_EQUAL(radio.GetBand().Highest(), 98.5e6);

	// Back on the SDR, it stays there
	receiver.SelectSource(kFirst);
	receiver.Update();
	CHECK_EQUAL(radio.GetBand().Highest(), 98.5e6);
	CHECK_EQUAL(receiver.CenterFrequency(), 100e6);
}

TEST(ReceiverTunesWithinTheRangeOfTheSdr)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	const FakeSource& source = tester.Active(receiver);
	CHECK_EQUAL(source.tunerFrequency, 100e6);
	CHECK(receiver.CanTune());
	CHECK_EQUAL(receiver.CenterRange().lowest, 1e6);
	CHECK_EQUAL(receiver.CenterRange().highest, 6e9);
	receiver.TuneSdr(433.92e6);
	CHECK_EQUAL(source.tunerFrequency, 433.92e6);
	CHECK_EQUAL(receiver.CenterFrequency(), 433.92e6);
	receiver.TuneSdr(-5);
	CHECK_EQUAL(receiver.CenterFrequency(), 1e6);
	receiver.TuneSdr(7e9);
	CHECK_EQUAL(receiver.CenterFrequency(), 6e9);

	// The next SDR gets the frequency that this one really had
	tester.Active(receiver).tunerRange = {24e6, 1.7e9};
	receiver.TuneSdr(7e9);
	receiver.SelectSource(kSecond);
	CHECK_EQUAL(receiver.CenterFrequency(), 1.7e9);

	// A range no wider than the span can't be tuned at all
	tester.Active(receiver).tunerRange = {1.7e9, 1.7e9};
	CHECK(!receiver.CanTune());
	CHECK_EQUAL(receiver.CenterRange().lowest, 1.7e9);
	CHECK_EQUAL(receiver.CenterRange().highest, 1.7e9);
	const int tuneCount = tester.Active(receiver).tuneCount;
	receiver.TuneSdr(1e9);
	CHECK_EQUAL(tester.Active(receiver).tuneCount, tuneCount);
}

TEST(ReceiverTunesThroughEveryKindOfConverter)
{
	struct Case
	{
		dsp::Converter converter;
		double rf; // of the tuner at 100 MHz
		double lowest;
		double highest;
	};
	const Case cases[] = {
		{{Mixing::None, 0}, 100e6, 1e6, 6e9},
		{{Mixing::SdrPlusLo, 9750e6}, 9850e6, 9751e6, 15'750e6},
		{{Mixing::SdrMinusLo, 125e6}, -25e6, -124e6, 5875e6},
		{{Mixing::LoMinusSdr, 5150e6}, 5050e6, -850e6, 5149e6},
	};
	ReceiverTester tester;
	for (const Case& expected : cases)
	{
		Receiver receiver(tester.registry, tester.app.context, kFirst);
		const FakeSource& source = tester.Active(receiver);
		// The tuner stays where it is
		receiver.SetConverter(expected.converter);
		CHECK(source.converter == expected.converter);
		CHECK(receiver.Converter() == expected.converter);
		CHECK_EQUAL(source.tunerFrequency, 100e6);
		CHECK_EQUAL(receiver.TunerFrequency(), 100e6);
		CHECK_EQUAL(receiver.CenterFrequency(), expected.rf);
		CHECK_EQUAL(receiver.CenterRange().lowest, expected.lowest);
		CHECK_EQUAL(receiver.CenterRange().highest, expected.highest);

		receiver.TuneSdr(expected.rf + 2e6);
		CHECK_EQUAL(source.tunerFrequency, expected.converter.IsMirroring() ? 98e6 : 102e6);
		CHECK_EQUAL(receiver.CenterFrequency(), expected.rf + 2e6);
		receiver.TuneSdr(-1e12);
		CHECK_EQUAL(receiver.CenterFrequency(), expected.lowest);
		receiver.TuneSdr(1e12);
		CHECK_EQUAL(receiver.CenterFrequency(), expected.highest);
		receiver.SetConverter({});
		CHECK_EQUAL(receiver.CenterFrequency(), expected.converter.IsMirroring() ? 1e6 : 6e9);
	}
}

TEST(ReceiverKeepsTheTunerStillWhileTheLoChanges)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	const FakeSource& source = tester.Active(receiver);
	receiver.SetConverter({Mixing::SdrPlusLo, 10'368'000'123.4});
	receiver.TuneSdr(10'500'000'001);
	const double tunerFrequency = source.tunerFrequency;
	for (int step = 0; step < 1000; ++step)
	{
		receiver.SetConverter({Mixing::SdrPlusLo, 10'368'000'123.4 + step * 0.1});
		CHECK_EQUAL(source.tunerFrequency, tunerFrequency);
	}
}

TEST(LockedReceiverKeepsItsTuning)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	modules::BasebandRecorder& recorder = receiver.Recorder();
	const dsp::Converter converter = {Mixing::LoMinusSdr, 10e9};
	receiver.SetConverter(converter);
	receiver.TuneSdr(9e9);
	const double center = receiver.CenterFrequency();
	FakeSource& source = tester.Active(receiver);
	source.status.state = SourceState::Running;
	receiver.Update();
	CHECK(receiver.CanTune());
	CHECK_EQUAL(receiver.LockHolder(), "");

	// From the press on, also within the same frame
	recorder.SetRecording(true);
	CHECK_EQUAL(receiver.LockHolder(), "Baseband");
	const int tuneCount = source.tuneCount;
	receiver.TuneSdr(8e9);
	source.SetLock("");
	receiver.SetConverter({});
	CHECK_EQUAL(source.tuneCount, tuneCount);
	CHECK_EQUAL(receiver.CenterFrequency(), center);
	CHECK(receiver.Converter() == converter);
	CHECK(!receiver.CanTune());
	CHECK_EQUAL(receiver.CenterRange().lowest, center);
	CHECK_EQUAL(receiver.CenterRange().highest, center);
	recorder.SetRecording(false);
	receiver.Update();
	CHECK_EQUAL(source.lockHolder, "");
	CHECK(receiver.CanTune());

	// Just below a power of two, the width of the span isn't exact
	receiver.TuneSdr(1e9);
	for (int tenth = 0; tenth < 10; ++tenth)
	{
		receiver.SetConverter({Mixing::SdrPlusLo, 0x1p33 - 1 - receiver.TunerFrequency() + tenth * 0.1});
		source.SetLock("Baseband");
		CHECK(!receiver.CanTune());
		source.SetLock("");
		CHECK(receiver.CanTune());
	}
}

// Armed, everything can still change. Play then begins the lock, and any end of the recording ends it.
TEST(ArmedRecordingLocksTheSdrWithPlay)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	FakeSource& source = tester.Active(receiver);
	receiver.Recorder().SetRecording(true);
	receiver.Update();
	CHECK_EQUAL(source.lockHolder, "");
	receiver.TuneSdr(433e6);
	CHECK_EQUAL(receiver.CenterFrequency(), 433e6);
	for (const SourceState state : {SourceState::Starting, SourceState::Running})
	{
		source.status.state = state;
		receiver.Update();
		CHECK_EQUAL(source.lockHolder, "Baseband");
		receiver.TuneSdr(100e6);
		CHECK_EQUAL(receiver.CenterFrequency(), 433e6);
	}
	receiver.Stop();
	receiver.Update();
	CHECK_EQUAL(source.lockHolder, "");
	receiver.TuneSdr(100e6);
	CHECK_EQUAL(receiver.CenterFrequency(), 100e6);

	// Another source isn't locked by a recording of the last one
	source.status.state = SourceState::Running;
	receiver.Recorder().SetRecording(true);
	receiver.Update();
	CHECK_EQUAL(source.lockHolder, "Baseband");
	receiver.SelectSource(kSecond);
	receiver.Update();
	CHECK_EQUAL(tester.Active(receiver).lockHolder, "");
}

TEST(AnotherFileEndsARecordingOfTheLastOne)
{
	using State = modules::RecordingStatus::State;
	const test::TemporaryFolder folder;
	RecordingReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	receiver.OpenFile(kPlayer, test::WriteRecording(folder, "a"));
	const modules::BasebandRecorder& recorder = receiver.Recorder();
	receiver.Recorder().SetRecording(true);
	receiver.Start();
	CHECK(test::UpdateUntil(receiver, [&] { return recorder.GetRecordingStatus().state == State::Recording; }));
	CHECK(!receiver.Recorder().CanTune());

	const std::filesystem::path other = test::WriteRecording(folder, "b");
	receiver.OpenFile(kPlayer, other);
	CHECK(receiver.Source().AsFileSource()->File() == other);
	CHECK(test::UpdateUntil(receiver, [&] { return recorder.GetRecordingStatus().state == State::Off; }));
	CHECK(recorder.GetRecordingStatus().bytes > 0);
	CHECK_EQUAL(tester.disk->finishCount, 1);
	CHECK_EQUAL(receiver.LockHolder(), "");
	CHECK(!receiver.IsRunning());
}

TEST(ReceiverListsTheBasebandRecordingItFinishes)
{
	using State = modules::RecordingStatus::State;
	const test::TemporaryFolder folder;
	RecordingReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	tester.Active(receiver).canClose = true;
	receiver.OpenFile(kPlayer, test::WriteRecording(folder, "a"));
	receiver.Recorder().SetRecording(true);
	receiver.Start();
	CHECK(test::UpdateUntil(
		receiver, [&] { return receiver.Recorder().GetRecordingStatus().state == State::Recording; }));
	tester.disk->isHeld = true;
	CHECK(test::UpdateUntil(receiver, [&] { return receiver.Recorder().GetRecordingStatus().bytesWaiting > 0; }));

	receiver.Close();
	CHECK_EQUAL(receiver.FinishingRecordings().size(), 1u);
	CHECK_EQUAL(receiver.FinishingRecordings()[0].label, "Baseband");
	CHECK(test::UpdateUntil(
		receiver, [&] { return receiver.FinishingRecordings()[0].status.state == State::Finishing; }));
	CHECK(receiver.FinishingRecordings()[0].status.bytesWaiting > 0);
	CHECK(!receiver.IsClosed());
	tester.disk->isHeld = false;
	CHECK(test::UpdateUntil(receiver, [&] { return receiver.IsClosed(); }));
	receiver.Update();
	CHECK(receiver.FinishingRecordings()[0].status.state == State::Off);
	CHECK_EQUAL(receiver.FinishingRecordings()[0].status.bytesWaiting, 0u);
	CHECK_EQUAL(tester.disk->finishCount, 1);
}

// Another press of REC waits for the next Play while the last file isn't on the disk yet
TEST(ReceiverListsWhatItFinishesBehindANewPress)
{
	using State = modules::RecordingStatus::State;
	RecordingReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	modules::BasebandRecorder& recorder = receiver.Recorder();
	FakeSource& source = tester.Active(receiver);
	source.canClose = true;
	recorder.SetRecording(true);
	tester.Begin(receiver);
	tester.SendBlock(source);
	CHECK(test::UpdateUntil(receiver, [&] { return tester.disk->openCount == 1; }));
	tester.disk->isHeld = true;
	source.EndRecordRun();
	// REC is released a moment after the file begins to be finished. Until then, a press changes nothing.
	CHECK(test::UpdateUntil(receiver, [&]
	{
		recorder.SetRecording(true);
		return recorder.GetRecordingStatus().state == State::Armed;
	}));

	receiver.Close();
	CHECK_EQUAL(receiver.FinishingRecordings().size(), 1u);
	CHECK(receiver.FinishingRecordings()[0].status.state == State::Finishing);
	receiver.Update();
	CHECK(receiver.FinishingRecordings()[0].status.bytesWaiting > 0);
	tester.disk->isHeld = false;
	CHECK(test::UpdateUntil(receiver, [&] { return receiver.IsClosed(); }));
	CHECK_EQUAL(tester.disk->openCount, 1);
	CHECK_EQUAL(tester.disk->finishCount, 1);
}

TEST(ReceiverKeepsTheTuningForTheNextSdr)
{
	const test::TemporaryFolder folder;
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kFirst);
	const dsp::Converter converter = {Mixing::SdrPlusLo, 1e9};
	receiver.SetConverter(converter);
	receiver.TuneSdr(1.2e9);

	// The file stores the RF
	receiver.OpenFile(kPlayer, test::WriteRecording(folder, "a"));
	CHECK(receiver.Converter() == dsp::Converter());
	CHECK_EQUAL(receiver.CenterFrequency(), 98e6);
	CHECK_EQUAL(receiver.TunerFrequency(), 98e6);
	CHECK(!receiver.CanTune());
	receiver.TuneSdr(99e6);
	receiver.SetConverter({Mixing::SdrPlusLo, 2e9});
	CHECK_EQUAL(receiver.CenterFrequency(), 98e6);

	receiver.SelectSource(kSecond);
	CHECK(receiver.Converter() == converter);
	CHECK(tester.Active(receiver).converter == converter);
	CHECK_EQUAL(receiver.CenterFrequency(), 1.2e9);

	// Without a file there is nothing to tune either
	receiver.SelectSource(kPlayer);
	receiver.Source().AsFileSource()->OpenFile("");
	CHECK(!receiver.CanTune());
}

// Everything a user can do, at any moment
TEST(ReceiverSurvivesQuickChanges)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path files[] = {
		test::WriteRecording(folder, "a"), test::WriteRecording(folder, "b"), "refused"};
	ReceiverTester tester;
	std::mt19937 random(1);
	for (int round = 0; round < 40; ++round)
	{
		Receiver receiver(tester.registry, tester.app.context, kPlayer);
		const auto reader = base::MakeRef<dsp::StreamReader>(50ms);
		receiver.ConnectSpectrum(reader);
		const auto updateAll = [&]
		{
			receiver.Update();
			ReadBlocks(*reader);
			for (FakeSource* const fake : tester.fakes)
				fake->canClose = true;
		};

		receiver.OpenFile(kPlayer, files[0]);
		for (int step = 0; step < 30; ++step)
		{
			switch (random() % 8)
			{
			case 0:
			case 1:
				receiver.Start();
				break;
			case 2:
				receiver.Stop();
				break;
			case 3:
				receiver.SelectSource(random() % 2 == 0 ? kFirst : kPlayer);
				break;
			case 4:
				receiver.OpenFile(kPlayer, files[random() % 3]);
				// One that vanishes after it was checked
				if (receiver.Source().AsFileSource() != nullptr && random() % 4 == 0)
					receiver.Source().AsFileSource()->OpenFile("missing");
				break;
			case 5:
				std::this_thread::sleep_for(std::chrono::microseconds(random() % 5000));
				break;
			case 6: receiver.AddDemodulator(modules::RadioModule::kTypeId); break;
			case 7:
				if (!receiver.Demodulators().empty())
					receiver.RemoveDemodulator(*receiver.Demodulators()[random() % receiver.Demodulators().size()]);
				break;
			}
			updateAll();
		}
		receiver.Close();
		CHECK(test::UpdateUntil(receiver, [&]
		{
			updateAll();
			return receiver.IsClosed();
		}));
	}
	CHECK(tester.fakes.empty());
	// Nothing is left in the mix
	CHECK_EQUAL(tester.app.mixer.InputCount(), 0u);
}

// As after an error in the main loop
TEST(ReceiverMayBeDestroyedWhileItRuns)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path file = test::WriteRecording(folder, "a");
	ReceiverTester tester;
	Receiver receiver(tester.registry, tester.app.context, kPlayer);
	receiver.OpenFile(kPlayer, file);
	receiver.Start();
	const auto reader = base::MakeRef<dsp::StreamReader>(100ms);
	receiver.ConnectSpectrum(reader);
	modules::IDemodulator* const radio = receiver.AddDemodulator(modules::RadioModule::kTypeId);
	receiver.AddDemodulator(modules::RadioModule::kTypeId);
	CHECK(test::UpdateUntil(receiver, [&] { return reader->Health().fill > 0; }));
	receiver.RemoveDemodulator(*radio);
}
