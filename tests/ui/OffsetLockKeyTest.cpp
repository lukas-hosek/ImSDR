// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/FakeDemodulator.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "ui/OffsetLockKey.hpp"

static const engine::SourceId kSdr = {"fake", "1"};
static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

// The key is in the top left corner
struct OffsetLockKeyTester
{
	OffsetLockKeyTester() { registry.Add(test::FakeDemodulator::Type()); }

	void ClickKey() { gui.Click({20, 20}); }
	// While the mouse is over the key
	std::string Tooltip()
	{
		gui.MoveTo({20, 20});
		return gui.ReadText();
	}
	bool LooksPressed()
	{
		gui.MoveTo({500, 500});
		return test::ImGuiTester::ColorAt({12, 13}) == bevel::GetStyle().colors.keyFaceOn;
	}

	std::set<test::FakeSource*> fakes;
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kSdr};
	ui::OffsetLockKey key{receiver};
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorPos({8, 8});
		key.Render();
	}};
};

TEST(OffsetLockKeySwitchesTheLock)
{
	OffsetLockKeyTester tester;
	CHECK(!tester.LooksPressed());
	tester.ClickKey();
	CHECK(tester.receiver.HasOffsetLock());
	CHECK(tester.LooksPressed());
	CHECK(tester.Tooltip().contains("Lock radios and the slice to the SDR's centre"));
	tester.ClickKey();
	CHECK(!tester.receiver.HasOffsetLock());
	CHECK(!tester.LooksPressed());
}

TEST(OffsetLockKeyIsGreyedOutWithAFile)
{
	OffsetLockKeyTester tester;
	for (const bool isOn : {false, true})
	{
		tester.receiver.SetOffsetLock(isOn);
		tester.receiver.SelectSource(kPlayer);
		tester.ClickKey();
		CHECK_EQUAL(tester.receiver.HasOffsetLock(), isOn);
		CHECK_EQUAL(tester.LooksPressed(), isOn);
		CHECK(tester.Tooltip().contains("Not used with a file: its centre can't move"));
		tester.receiver.SelectSource(kSdr);
		tester.ClickKey();
		CHECK_EQUAL(tester.receiver.HasOffsetLock(), !isOn);
	}
}

// It moves nothing then, but counts as soon as the recording is over
TEST(OffsetLockKeyWorksWhileTheSdrIsLocked)
{
	OffsetLockKeyTester tester;
	dynamic_cast<test::FakeSource&>(tester.receiver.Source()).status.state = modules::SourceState::Running;
	tester.receiver.Recorder().SetRecording(true);
	CHECK(!tester.receiver.LockHolder().empty());
	tester.ClickKey();
	CHECK(tester.receiver.HasOffsetLock());
	tester.receiver.TuneSdr(105e6);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 100e6);
}

TEST(OffsetLockDragsOnTheGridOfTheSelectedModule)
{
	OffsetLockKeyTester tester;
	engine::Receiver& receiver = tester.receiver;
	receiver.Recorder().SetSettings({.capture = modules::BasebandCapture::Slice, .sliceWidth = 1'000'000});
	receiver.TuneSdr(100.625e6);
	receiver.MoveBand(receiver.Recorder(), 99e6);
	modules::IDemodulator& demodulator = *receiver.AddDemodulator(test::FakeDemodulator::kTypeId);
	receiver.MoveBand(*demodulator.AsTunable(), 102.8e6);
	CHECK(!tester.key.DragGrid());

	receiver.SetOffsetLock(true);
	const auto check = [&tester](double offset, double step)
	{
		const std::optional<ui::SpanGrid> grid = tester.key.DragGrid();
		CHECK(grid.has_value());
		CHECK_EQUAL(grid->offset, offset);
		CHECK_EQUAL(grid->step, step);
		CHECK_EQUAL(grid->centers.lowest, 1e6);
		CHECK_EQUAL(grid->centers.highest, 6e9);
	};
	check(2.175e6, 1000);
	receiver.Select(receiver.Recorder());
	check(-1.625e6, 25e3);

	// What has no band has no grid either
	receiver.Recorder().SetSettings({.capture = modules::BasebandCapture::Full});
	CHECK(!tester.key.DragGrid());
	receiver.Select(receiver.Source());
	CHECK(!tester.key.DragGrid());
}
