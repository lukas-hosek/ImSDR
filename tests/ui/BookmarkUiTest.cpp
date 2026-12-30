// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/FakeDemodulator.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "ui/BandOverlay.hpp"
#include "ui/PlaceBookmarks.hpp"
#include "ui/SpectrumBookmarks.hpp"

#include <optional>
#include <set>
#include <string>
#include <vector>

using engine::Bookmark;
using test::FakeDemodulator;
using test::FakeSource;
using ui::BookmarkTag;

constexpr float kBookmarkRowHeight = 22;
static const engine::SourceId kBookmarkedSdr = {"fake", "1"};
static const engine::SourceId kBookmarkPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

// The keys of the spectrum's bookmarks at the right end of a bar, and an SDR with a span of 8 MHz around 100 MHz
struct SpectrumBookmarksTester
{
	SpectrumBookmarksTester()
	{
		registry.Add(FakeDemodulator::Type());
		static_cast<void>(receiver.AddDemodulator(FakeDemodulator::kTypeId));
	}

	FakeSource& Sdr() { return dynamic_cast<FakeSource&>(receiver.Source()); }
	// Those that can be used
	std::vector<ImVec2> Keys() { return gui.FindControls({kKeysLeft, 15}, {999, 15}); }
	// Those that can be clicked, from the top. The list has to be open.
	std::vector<ImVec2> Rows() { return gui.FindControls({kKeysLeft - 100, 50}, {kKeysLeft - 100, 400}); }
	ImVec2 Cross(ImVec2 row) { return gui.FindControls({row.x, row.y}, {999, row.y}).at(1); }
	void Add(double center, const char* name = "x", Bookmark::Kind kind = Bookmark::Kind::Demodulator)
	{
		store.Add({.kind = kind, .demodulatorType = std::string(FakeDemodulator::kTypeId), .name = name,
			.band = {.center = center, .lowEdge = -100e3, .highEdge = 100e3}, .state = "{}"});
	}
	void Open() { gui.Click(Keys().back()); }
	// Earlier clicks don't count as the first one of a double click then
	void Wait()
	{
		for (int frame = 0; frame < 30; ++frame)
			gui.Frame();
	}
	// Greyed out, the only row's name isn't
	bool IsNameBright()
	{
		gui.MoveTo({100, 600});
		const ImRect line(0, row.y - kBookmarkRowHeight / 2, 1000, row.y + kBookmarkRowHeight / 2);
		return test::ImGuiTester::Extent(bevel::GetStyle().colors.text, line).GetWidth() > 0;
	}
	// The tooltip of the only row
	std::string Reason()
	{
		gui.MoveTo(row);
		return gui.ReadText();
	}

	static constexpr float kKeysLeft = 900;
	const ImVec2 row{kKeysLeft - 100, 85};
	const test::TemporaryFolder folder;
	std::set<FakeSource*> sources;
	modules::ModuleRegistry registry = test::MakeSources(sources);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kBookmarkedSdr};
	engine::BookmarkStore store{folder.Path() / "bookmarks.json"};
	ui::SpectrumBookmarks bookmarks{receiver, store};
	ui::PlaceBookmarks places{receiver, store};
	bool hasPlaces = false;
	test::ImGuiTester gui{[this]
	{
		receiver.Update();
		ImGui::SetCursorScreenPos({kKeysLeft, 5});
		bookmarks.Render(ImRect(0, 40, 1000, 700));
		if (hasPlaces)
		{
			ImGui::SetCursorScreenPos({kKeysLeft, 660});
			places.Render(ImRect(0, 40, 1000, 650));
		}
	}};
};

TEST(NewSpectrumBookmarkIsNamedInTheList)
{
	SpectrumBookmarksTester tester;
	CHECK_EQUAL(tester.Keys().size(), 2u);
	tester.gui.Click(tester.Keys()[0]);
	CHECK_EQUAL(tester.store.Signals().size(), 1u);
	CHECK_EQUAL(tester.store.Signals().back().name, "Fake station");
	CHECK(tester.gui.ReadText().contains("SPECTRUM BOOKMARKS · 1"));
	tester.gui.Type("Mine");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.store.Signals().back().name, "Mine");
	// The list stays open
	CHECK(tester.gui.ReadText().contains("Mine"));

	// Enter takes the name as it was proposed, and Esc keeps it too
	for (const ImGuiKey key : {ImGuiKey_Enter, ImGuiKey_Escape})
	{
		tester.gui.Click({100, 600});
		CHECK(!tester.gui.ReadText().contains("SPECTRUM BOOKMARKS"));
		tester.gui.Click(tester.Keys()[0]);
		if (key == ImGuiKey_Escape)
			tester.gui.Type("Not this");
		tester.gui.Key(key);
		CHECK_EQUAL(tester.store.Signals().back().name, "Fake station");
	}
	CHECK_EQUAL(tester.store.Signals().size(), 3u);

	// What is typed when the list closes counts
	tester.gui.Click({100, 600});
	tester.gui.Click(tester.Keys()[0]);
	tester.gui.Type("Closed");
	tester.gui.Click({100, 600});
	CHECK_EQUAL(tester.store.Signals().back().name, "Closed");
	// Also if something else closes it, such as a dialog that opens
	tester.gui.Click(tester.Keys()[0]);
	tester.gui.Type("Shut");
	ImGui::ClosePopupToLevel(0, false);
	tester.gui.Frame();
	CHECK_EQUAL(tester.store.Signals().back().name, "Shut");
}

TEST(SpectrumBookmarkTunesRenamesAndDisappears)
{
	SpectrumBookmarksTester tester;
	tester.Open();
	CHECK(tester.gui.ReadText().contains("No bookmarks yet"));
	tester.Add(98.7e6, "First");
	tester.Add(103e6, "Second");
	tester.gui.Frame();
	const std::vector<ImVec2> rows = tester.Rows();
	CHECK_EQUAL(rows.size(), 2u);
	const modules::ITunable& tunable = *tester.receiver.Demodulators()[0]->AsTunable();
	tester.gui.Click(rows[0]);
	CHECK_EQUAL(tunable.GetBand().center, 98.7e6);
	tester.gui.Click(rows[1]);
	CHECK_EQUAL(tunable.GetBand().center, 103e6);
	CHECK(tester.gui.ReadText().contains("SPECTRUM BOOKMARKS · 2"));

	tester.Wait();
	tester.gui.Click(rows[0]);
	tester.gui.Click(rows[0]);
	tester.gui.Type("Renamed");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.store.Signals()[0].name, "Renamed");
	tester.gui.Click(tester.Cross(rows[0]));
	CHECK_EQUAL(tester.store.Signals().size(), 1u);
	CHECK_EQUAL(tester.store.Signals()[0].name, "Second");
}

TEST(SpectrumBookmarkTellsWhyItCannotBeUsed)
{
	SpectrumBookmarksTester tester;
	tester.Add(98.7e6);
	tester.Open();
	CHECK_EQUAL(tester.Rows().size(), 1u);
	CHECK(tester.IsNameBright());
	const auto replace = [&tester](double center, Bookmark::Kind kind = Bookmark::Kind::Demodulator)
	{
		tester.store.RemoveSignal(0);
		tester.Add(center, "x", kind);
	};
	replace(8e9);
	CHECK(tester.Reason().contains("Out of range for this SDR and converter"));
	CHECK(!tester.IsNameBright());
	const double before = tester.receiver.Demodulators()[0]->AsTunable()->GetBand().center;
	tester.gui.Click(tester.row);
	CHECK_EQUAL(tester.receiver.Demodulators()[0]->AsTunable()->GetBand().center, before);

	tester.receiver.Recorder().SetRecording(true);
	tester.Sdr().status.state = modules::SourceState::Running;
	replace(200e6);
	CHECK(tester.Reason().contains("Outside the span, and the SDR is locked while Baseband records"));
	replace(101e6, Bookmark::Kind::Slice);
	CHECK(tester.Reason().contains("Locked while Baseband records"));
	replace(101e6);
	CHECK(!tester.Reason().contains("ocked"));

	// A file
	tester.receiver.SelectSource(kBookmarkPlayer);
	CHECK(tester.Reason().contains("No file is open"));
	tester.folder.Write("a.sigmf-data", std::string(400'000, '\0'));
	tester.receiver.OpenFile(kBookmarkPlayer, tester.folder.Write("a.sigmf-meta", R"({
		"global": {"core:datatype": "ci16_le", "core:sample_rate": 1e6},
		"captures": [{"core:sample_start": 0, "core:frequency": 98e6}]})"));
	CHECK(tester.Reason().contains("Outside the span of this file"));
	replace(98e6, Bookmark::Kind::Baseband);
	CHECK(tester.Reason().contains("A file can't be retuned"));
}

// The player has no span without a file. A demodulator still has a frequency.
TEST(SpectrumBookmarkNeedsSomethingToRemember)
{
	SpectrumBookmarksTester tester;
	tester.receiver.SelectSource(kBookmarkPlayer);
	CHECK_EQUAL(tester.Keys().size(), 2u);
	tester.receiver.Select(tester.receiver.Source());
	CHECK_EQUAL(tester.Keys().size(), 1u);
}

TEST(OnlyOneListOfBookmarksOpens)
{
	SpectrumBookmarksTester tester;
	tester.receiver.SelectSource(kBookmarkPlayer);
	tester.hasPlaces = true;
	// An open list covers the keys
	const ImVec2 placesKey = tester.gui.FindControls({tester.kKeysLeft, 670}, {999, 670}).at(0);
	tester.Open();
	CHECK(tester.gui.ReadText().contains("SPECTRUM BOOKMARKS · 0"));
	CHECK(!tester.gui.ReadText().contains("Click to jump"));
	// The first click only closes this list
	tester.gui.Click(placesKey);
	tester.gui.Click(placesKey);
	CHECK(!tester.gui.ReadText().contains("SPECTRUM BOOKMARKS"));
	CHECK(tester.gui.ReadText().contains("Click to jump"));
}

TEST(SpectrumShowsItsBookmarks)
{
	SpectrumBookmarksTester tester;
	tester.store.Add({.kind = Bookmark::Kind::Baseband, .name = "FM band", .description = "Baseband",
		.band = {.center = 98e6}});
	tester.Add(9e9);
	const std::vector<BookmarkTag> tags = tester.bookmarks.Tags();
	CHECK_EQUAL(tags.size(), 2u);
	CHECK_EQUAL(tags[0].frequency, 98e6);
	CHECK_EQUAL(tags[0].name, "FM band");
	CHECK_EQUAL(tags[0].tooltip, "FM band · 98.000 · Baseband");
	CHECK(tags[0].isEnabled);
	CHECK(!tags[1].isEnabled);
	CHECK(tags[1].tooltip.contains("\nOut of range for this SDR and converter"));
	tester.bookmarks.Apply(0);
	CHECK_EQUAL(tester.receiver.CenterFrequency(), 98e6);

	// The list marks it too
	tester.Open();
	const float listTop = tester.Rows().at(0).y - kBookmarkRowHeight / 2;
	CHECK_EQUAL(test::ImGuiTester::MarkedRow(ImRect(0, listTop, 1000, 700), kBookmarkRowHeight), 0);
}

// 100 kHz for each pixel, from 50 to 150 MHz, as in the spectrum view
struct BookmarkTagsTester
{
	// Without the band, which is a control too
	std::vector<ImVec2> FindTags()
	{
		hasBand = false;
		const std::vector<ImVec2> found = gui.FindControls({0, kTagsY}, {999, kTagsY});
		hasBand = true;
		return found;
	}

	std::vector<BookmarkTag> tags;
	std::vector<size_t> clicked;
	bool hasBand = true; // under the tags
	bool hasBandAction = false;
	ui::BookmarkTags bookmarkTags;
	ui::BandOverlay overlay;
	test::ImGuiTester gui{[this]
	{
		const ImRect spectrum(0, 0, 1000, 300);
		const ui::FrequencyAxis axis({50e6, 150e6}, 0, 1000);
		const std::vector<ui::BandMarker> bands{
			{.band = {.center = 100e6, .lowEdge = -1e6, .highEdge = 1e6}, .isSelected = true}};
		if (const std::optional<size_t> index = bookmarkTags.HandleClicks(spectrum, axis, tags))
			clicked.push_back(*index);
		if (hasBand)
			hasBandAction |= overlay.Render(spectrum, ImRect(0, 320, 1000, 600), axis, axis.Range(), bands).has_value();
		bookmarkTags.Draw(spectrum, axis, tags);
	}};
	static constexpr float kTagsY = 285;
};

TEST(BookmarkTagsAreClickedBeforeTheBands)
{
	BookmarkTagsTester tester;
	tester.tags = {{.frequency = 70e6, .name = "One"}, {.frequency = 100e6, .name = "Two", .tooltip = "Tip of two"},
		{.frequency = 130e6, .name = "Off", .tooltip = "Reason", .isEnabled = false}};
	const std::vector<ImVec2> found = tester.FindTags();
	CHECK_EQUAL(found.size(), 3u);
	CHECK_NEAR(found.at(0).x, 200, 2);
	CHECK_NEAR(found.at(1).x, 500, 2);
	CHECK_NEAR(found.at(2).x, 800, 2);
	for (const ImVec2 tag : found)
		tester.gui.Click(tag);
	CHECK(tester.clicked == std::vector<size_t>({0, 1}));
	CHECK(!tester.hasBandAction);
	CHECK(tester.gui.ReadText().contains("Reason"));
	tester.gui.MoveTo(found[1]);
	CHECK(tester.gui.ReadText().contains("Tip of two"));
	// Beside the tag, the band gets the click
	tester.gui.Click({500, 200});
	CHECK(tester.hasBandAction);
}

TEST(BookmarkTagsStayInsideTheView)
{
	BookmarkTagsTester tester;
	tester.tags = {{.frequency = 40e6, .name = "x"}, {.frequency = 51.5e6, .name = "x"},
		{.frequency = 148.5e6, .name = "x"}, {.frequency = 200e6, .name = "x"}};
	CHECK(tester.FindTags().empty());
	// Of two in the same place, the one that was added last is on top
	tester.tags = {{.frequency = 53e6, .name = "x"}, {.frequency = 147e6, .name = "x"},
		{.frequency = 147.05e6, .name = "x"}};
	tester.gui.Click({970, tester.kTagsY});
	CHECK(tester.clicked == std::vector<size_t>({2}));
	CHECK_NEAR(tester.FindTags().at(0).x, 30, 2);
}
