// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/TransportBar.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"

#include <chrono>
#include <functional>
#include <optional>
#include <set>
#include <thread>

using namespace std::chrono_literals;

static const engine::SourceId kSdr = {"fake", "1"};
static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};
constexpr float kBarTop = 600;

struct TransportBarTester
{
	modules::ITransport& Transport() { return *receiver.Source().Transport(); }
	// From left to right: to the start, Play, Stop, the time line and the eject key, as far as they can be used
	std::vector<ImVec2> Controls()
	{
		const float middle = kBarTop + ui::TransportBar::Height() / 2;
		return gui.FindControls({0, middle}, {999, middle});
	}
	void OpenFile()
	{
		folder.Write("a.sigmf-data", std::string(400'000, '\0'));
		receiver.OpenFile(kPlayer, folder.Write("a.sigmf-meta", R"({
			"global": {"core:datatype": "ci16_le", "core:sample_rate": 1e6},
			"captures": [{"core:sample_start": 0, "core:frequency": 98e6}]})"));
	}
	void UpdateUntil(const std::function<bool()>& isDone)
	{
		for (int round = 0; round < 5000 && !isDone(); ++round)
		{
			gui.Frame();
			std::this_thread::sleep_for(1ms);
		}
		CHECK(isDone());
	}

	const test::TemporaryFolder folder;
	std::set<test::FakeSource*> fakes;
	const modules::ModuleRegistry registry = test::MakeSources(fakes);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kPlayer};
	ui::TransportBar bar{receiver};
	std::optional<engine::SourceId> sdr = kSdr;
	test::ImGuiTester gui{[this]
	{
		receiver.Update();
		ImGui::SetCursorScreenPos({0, kBarTop});
		bar.Render(1000, sdr);
	}};
};

TEST(TransportBarPlaysAFile)
{
	TransportBarTester tester;
	// Without a file only the way back to the SDR is open
	CHECK_EQUAL(tester.Controls().size(), 1u);

	tester.OpenFile();
	const std::vector<ImVec2> controls = tester.Controls();
	CHECK_EQUAL(controls.size(), 5u);
	tester.gui.Click(controls[1]);
	CHECK(tester.receiver.IsRunning());
	tester.UpdateUntil([&tester] { return tester.Transport().Position() > 0.01; });
	// Play again doesn't stop it
	tester.gui.Click(controls[1]);
	CHECK(tester.receiver.IsRunning());
	tester.gui.Click(controls[2]);
	CHECK(!tester.receiver.IsRunning());
	const double stoppedAt = tester.Transport().Position();
	CHECK(stoppedAt > 0.01);
	tester.UpdateUntil(
		[&tester] { return tester.receiver.Source().GetStatus().state == modules::SourceState::Stopped; });
	CHECK_EQUAL(tester.Transport().Position(), stoppedAt);

	// The time line jumps, the first key goes back to the start
	tester.gui.Click(controls[3]);
	CHECK_NEAR(tester.Transport().Position(), 0.05, 0.001);
	tester.gui.Click(controls[0]);
	CHECK_EQUAL(tester.Transport().Position(), 0.0);

	tester.gui.Click(controls[4]);
	CHECK(tester.receiver.ActiveSource() == kSdr);
}

TEST(TransportBarCanGoBackOnlyToAnSdrThatIsThere)
{
	TransportBarTester tester;
	tester.OpenFile();
	tester.sdr.reset();
	CHECK_EQUAL(tester.Controls().size(), 4u);
}
