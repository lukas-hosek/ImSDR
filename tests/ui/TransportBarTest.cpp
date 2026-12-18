// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/TransportBar.hpp"
#include "support/FakeDemodulator.hpp"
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
	// From left to right: to the start, Play, Stop, the time line, the keys of the bookmarks and the eject key, as far
	// as they can be used
	std::vector<ImVec2> Controls()
	{
		const float middle = kBarTop + ui::TransportBar::Height() / 2;
		return gui.FindControls({0, middle}, {999, middle});
	}
	// 0.1 s long
	void OpenFile(const std::string& name = "a")
	{
		folder.Write(name + ".sigmf-data", std::string(400'000, '\0'));
		receiver.OpenFile(kPlayer, folder.Write(name + ".sigmf-meta", R"({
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
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kPlayer};
	engine::BookmarkStore bookmarks{folder.Path() / "bookmarks.json"};
	ui::TransportBar bar{receiver, bookmarks};
	std::optional<engine::SourceId> sdr = kSdr;
	test::ImGuiTester gui{[this]
	{
		receiver.Update();
		// Like the main view, which has the bar only for a source that plays files
		if (receiver.Source().AsFileSource() == nullptr)
			return;
		ImGui::SetCursorScreenPos({0, kBarTop});
		bar.Render(1000, sdr, ImRect(0, 0, 1000, kBarTop - 10));
	}};
};

TEST(TransportBarPlaysAFile)
{
	TransportBarTester tester;
	// Without a file only the way back to the SDR is open, and the empty list of bookmarks
	CHECK_EQUAL(tester.Controls().size(), 2u);

	tester.OpenFile();
	const std::vector<ImVec2> controls = tester.Controls();
	CHECK_EQUAL(controls.size(), 7u);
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

	tester.gui.Click(controls[6]);
	CHECK(tester.receiver.ActiveSource() == kSdr);
}

TEST(TransportBarCanGoBackOnlyToAnSdrThatIsThere)
{
	TransportBarTester tester;
	tester.OpenFile();
	tester.sdr.reset();
	CHECK_EQUAL(tester.Controls().size(), 6u);
}

TEST(TransportBarKeepsPlacesOfARecording)
{
	TransportBarTester tester;
	tester.OpenFile();
	tester.registry.Add(test::FakeDemodulator::Type());
	tester.receiver.Select(*tester.receiver.AddDemodulator(test::FakeDemodulator::kTypeId));
	const std::vector<ImVec2> controls = tester.Controls();
	const std::filesystem::path file = tester.receiver.Source().AsFileSource()->File();
	// In the middle, then at the start, which comes first in the list
	for (const double position : {0.05, 0.0})
	{
		tester.Transport().Seek(position);
		tester.gui.Click(controls[4]);
		tester.gui.Key(ImGuiKey_Enter);
		tester.gui.Click({100, 100});
	}
	CHECK_EQUAL(tester.bookmarks.Places(file).size(), 2u);
	CHECK_EQUAL(tester.bookmarks.Places(file)[0].position, 0.0);
	CHECK_NEAR(tester.bookmarks.Places(file)[1].position, 0.5, 1e-6);
	// The selected module names it
	CHECK_EQUAL(tester.bookmarks.Places(file)[1].name, "Fake station");
	// The time line marks it, here in the middle
	const ImRect middle(controls[3].x - 5, kBarTop, controls[3].x + 5, kBarTop + ui::TransportBar::Height() / 2);
	CHECK(test::ImGuiTester::Extent(bevel::GetStyle().colors.accentText, middle).GetWidth() > 0);

	// The list opens upwards
	tester.gui.Click(controls[5]);
	CHECK(tester.gui.ReadText().contains("BOOKMARKS · 2"));
	const std::vector<ImVec2> rows = tester.gui.FindControls({900, 300}, {900, kBarTop - 15});
	CHECK_EQUAL(rows.size(), 2u);
	tester.gui.Click(rows[1]);
	CHECK_NEAR(tester.Transport().Position(), 0.05, 1e-6);
	tester.gui.Click(rows[1]);
	tester.gui.Type("Burst");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.bookmarks.Places(file)[1].name, "Burst");
	tester.gui.Click(tester.gui.FindControls(rows[0], {999, rows[0].y}).at(1));
	CHECK_EQUAL(tester.bookmarks.Places(file).size(), 1u);
	CHECK_EQUAL(tester.bookmarks.Places(file)[0].name, "Burst");
}

TEST(EveryRecordingHasItsOwnPlaces)
{
	TransportBarTester tester;
	tester.OpenFile("a");
	const std::filesystem::path first = tester.receiver.Source().AsFileSource()->File();
	tester.gui.Click(tester.Controls()[4]);
	tester.gui.Type("Of the first");
	// From the file dialog, which is a window of the desktop
	tester.OpenFile("b");
	tester.gui.Frame();
	const std::filesystem::path second = tester.receiver.Source().AsFileSource()->File();
	CHECK_EQUAL(tester.bookmarks.Places(first).at(0).name, "Of the first");
	CHECK(tester.bookmarks.Places(second).empty());
	CHECK(tester.gui.ReadText().contains("BOOKMARKS · 0"));
	// The one that was marked was of the first
	tester.bookmarks.Add(second, {0.5, "Of the second"});
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Of the second"));
	CHECK_EQUAL(test::ImGuiTester::MarkedRow(ImRect(0, 0, 1000, kBarTop), kBarTop), -1);
}
