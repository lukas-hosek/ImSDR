// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"
#include "modules/sources/player/PlayerSource.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <chrono>
#include <functional>
#include <random>
#include <set>
#include <thread>

using namespace std::chrono_literals;
using engine::Receiver;
using engine::SourceId;
using modules::SourceState;

// The test decides when it has stopped or closed
class FakeSource final : public modules::IIqSource
{
public:
	FakeSource(std::string deviceId, std::set<FakeSource*>& instances)
		: deviceId(std::move(deviceId)), _instances(instances)
	{
		_instances.insert(this);
	}

	~FakeSource() override { _instances.erase(this); }

	std::string_view TypeId() const override { return "fake"; }
	std::string Label() const override { return "Fake"; }
	void Update() override { ++updateCount; }
	std::string SaveState() const override { return state; }
	std::expected<void, std::string> LoadState(std::string_view json, modules::StateUse) override
	{
		state = json;
		return {};
	}
	std::string ProposeBookmarkName() const override { return ""; }
	dsp::QueueHealth Health() const override { return health; }
	void Close() override { isClosing = true; }
	bool IsClosed() const override { return isClosing && canClose; }

	void Start() override
	{
		if (status.state == SourceState::Stopped)
			status.state = SourceState::Running;
	}
	void Stop() override
	{
		if (status.state == SourceState::Running)
			status.state = SourceState::Stopping;
	}
	modules::SourceStatus GetStatus() const override { return status; }
	modules::FrequencyRange GetTunableRange() const override { return {}; }
	void Tune(double, const dsp::Converter&) override {}
	double CenterFrequency() const override { return 0; }
	double SampleRate() const override { return 0; }
	void SetLock(std::string_view) override {}
	std::string DescribeHardware() const override { return ""; }
	dsp::BlockStream& DspStream() override { return _dspStream; }
	dsp::BlockStream& RecordStream() override { return _recordStream; }

	// One run with one block on the DSP stream
	void PlayBlock(double centerFrequency)
	{
		_dspStream.BeginRun({.sampleRate = 1000, .maxBlockSamples = 10}, _pool);
		{
			const dsp::BlockPool::Reservation reservation = _pool.Reserve(1);
			const base::Ref<dsp::Block> block = _pool.TryAcquire();
			block->Prepare({.centerFrequency = centerFrequency}, dsp::SampleFormat::Cf32, 10);
			_dspStream.Publish(block);
		}
		_dspStream.EndRun(dsp::RunEnd::Stopped);
		_dspStream.ReleaseRun();
	}

	const std::string deviceId;
	std::string state = "default";
	modules::SourceStatus status;
	dsp::QueueHealth health;
	int updateCount = 0;
	bool isClosing = false;
	bool canClose = false;

private:
	std::set<FakeSource*>& _instances;
	dsp::BlockPool _pool{10 * sizeof(std::complex<float>)};
	dsp::BlockStream _dspStream;
	dsp::BlockStream _recordStream;
};

class FakeProvider final : public modules::ISourceProvider
{
public:
	explicit FakeProvider(std::set<FakeSource*>& instances) : _instances(instances) {}

	std::string_view TypeId() const override { return "fake"; }
	std::string_view Name() const override { return "Fake"; }
	std::vector<modules::SourceDevice> Devices() const override { return {}; }
	std::unique_ptr<modules::IIqSource> Create(modules::ModuleContext&, std::string_view deviceId) override
	{
		return std::make_unique<FakeSource>(std::string(deviceId), _instances);
	}

private:
	std::set<FakeSource*>& _instances;
};

static const SourceId kFirst = {"fake", "1"};
static const SourceId kSecond = {"fake", "2"};
static const SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

struct ReceiverTester
{
	ReceiverTester()
	{
		registry.Add(std::make_unique<FakeProvider>(fakes));
		registry.Add(std::make_unique<modules::PlayerProvider>());
	}

	FakeSource& Active(Receiver& receiver) const { return dynamic_cast<FakeSource&>(receiver.Source()); }

	std::set<FakeSource*> fakes; // all that exist
	modules::ModuleRegistry registry;
};

TEST(ReceiverStartsWithTheGivenSource)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, {}, kSecond);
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
		Receiver receiver(tester.registry, {}, {"nothing", ""});
	}
	catch (const std::invalid_argument&)
	{
		hasThrown = true;
	}
	CHECK(hasThrown);

	Receiver receiver(tester.registry, {}, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.SelectSource({"nothing", ""});
	CHECK(receiver.ActiveSource() == kFirst);
	CHECK(!first.isClosing);
}

TEST(ReceiverSwitchesTheSource)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, {}, kFirst);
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
	Receiver receiver(tester.registry, {}, kFirst);
	receiver.Start();
	receiver.SelectSource(kFirst);
	CHECK(receiver.IsRunning());
	CHECK_EQUAL(tester.fakes.size(), 1u);
}

TEST(ReceiverKeepsTheSettingsOfEveryDevice)
{
	ReceiverTester tester;
	Receiver receiver(tester.registry, {}, kFirst);
	tester.Active(receiver).state = "first";
	receiver.SelectSource(kSecond);
	CHECK_EQUAL(tester.Active(receiver).state, "default");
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
	Receiver receiver(tester.registry, {}, kFirst);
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
	Receiver receiver(tester.registry, {}, kFirst);
	tester.Active(receiver).health = {.fill = 0.25f, .gaps = 3};
	tester.Active(receiver).status.hardwareGaps = 4;
	CHECK_EQUAL(receiver.BufferFill(), 0.25f);
	CHECK_EQUAL(receiver.DroppedCount(), 7u);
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
	Receiver receiver(tester.registry, {}, kFirst);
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
	Receiver receiver(tester.registry, {}, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.SelectSource(kSecond);
	FakeSource& second = tester.Active(receiver);
	CHECK(!receiver.IsClosed());

	receiver.Close();
	receiver.Update();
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
	Receiver receiver(tester.registry, {}, kFirst);
	FakeSource& first = tester.Active(receiver);
	receiver.SelectSource(kSecond);
	tester.Active(receiver).canClose = true;
	receiver.Close();
	receiver.Update();
	CHECK(!receiver.IsClosed());
	first.canClose = true;
	receiver.Update();
	CHECK(receiver.IsClosed());
}

static std::filesystem::path WriteRecording(const test::TemporaryFolder& folder, const std::string& name)
{
	folder.Write(name + ".sigmf-data", std::string(400'000, 'x')); // 0.1 s
	return folder.Write(name + ".sigmf-meta", R"({
		"global": {"core:datatype": "ci16_le", "core:sample_rate": 1e6},
		"captures": [{"core:sample_start": 0, "core:frequency": 98e6}]})");
}

static bool UpdateUntil(Receiver& receiver, const std::function<bool()>& isDone)
{
	for (int round = 0; round < 5000; ++round)
	{
		receiver.Update();
		if (isDone())
			return true;
		std::this_thread::sleep_for(1ms);
	}
	return false;
}

TEST(ReceiverOpensFiles)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path file = WriteRecording(folder, "a");
	ReceiverTester tester;
	Receiver receiver(tester.registry, {}, kFirst);
	receiver.OpenFile(kPlayer, file);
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
	while (receiver.Source().GetStatus().state != SourceState::Stopped)
		receiver.Update();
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
	receiver.OpenFile(kPlayer, "other");
	CHECK(receiver.Source().AsFileSource()->File() == file);
}

// Everything a user can do, at any moment
TEST(ReceiverSurvivesQuickChanges)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path files[] = {WriteRecording(folder, "a"), WriteRecording(folder, "b"), "missing"};
	ReceiverTester tester;
	std::mt19937 random(1);
	for (int round = 0; round < 40; ++round)
	{
		Receiver receiver(tester.registry, {}, kPlayer);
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
			switch (random() % 6)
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
				break;
			case 5:
				std::this_thread::sleep_for(std::chrono::microseconds(random() % 5000));
				break;
			}
			updateAll();
		}
		receiver.Close();
		CHECK(UpdateUntil(receiver, [&]
		{
			updateAll();
			return receiver.IsClosed();
		}));
	}
	CHECK(tester.fakes.empty());
}

// As after an error in the main loop
TEST(ReceiverMayBeDestroyedWhileItRuns)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path file = WriteRecording(folder, "a");
	ReceiverTester tester;
	Receiver receiver(tester.registry, {}, kPlayer);
	receiver.OpenFile(kPlayer, file);
	receiver.Start();
	const auto reader = base::MakeRef<dsp::StreamReader>(100ms);
	receiver.ConnectSpectrum(reader);
	CHECK(UpdateUntil(receiver, [&] { return reader->Health().fill > 0; }));
}
