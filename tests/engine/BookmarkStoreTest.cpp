// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/BookmarkStore.hpp"
#include "io/TextFile.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <filesystem>
#include <string>
#include <vector>

using engine::Bookmark;
using engine::BookmarkStore;

static const std::filesystem::path kRecording = "/recordings/ü 1.sigmf-meta";

static Bookmark MakeSignal(const std::string& name)
{
	return {
		.kind = Bookmark::Kind::Demodulator,
		.demodulatorType = "radio",
		.name = name,
		.description = "Radio · USB",
		.band = {.center = 14'200'000.5, .lowEdge = 300, .highEdge = 2700},
		.state = R"({"mode":"usb"})",
	};
}

// The names in their order, separated by spaces
template <class Bookmarks>
static std::string Names(const Bookmarks& bookmarks)
{
	std::string names;
	for (const auto& bookmark : bookmarks)
		names += (names.empty() ? "" : " ") + bookmark.name;
	return names;
}

TEST(BookmarksComeBackAfterEveryChange)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Path() / "config" / "bookmarks.json";
	// As after a crash right now
	const auto afterACrash = [&path]
	{
		BookmarkStore store(path);
		CHECK(store.Load().empty());
		return store;
	};
	BookmarkStore store(path);
	CHECK(store.Load().empty());
	CHECK(store.Signals().empty());

	CHECK_EQUAL(store.Add(MakeSignal("one")), 0u);
	CHECK_EQUAL(store.Add({.name = "two", .description = "Baseband", .band = {.center = -5e6}}), 1u);
	CHECK_EQUAL(store.Add({.kind = Bookmark::Kind::Slice, .name = "\"three\"\n", .state = "{}"}), 2u);
	CHECK(store.SaveError().empty());
	const std::vector<Bookmark> signals = afterACrash().Signals();
	CHECK_EQUAL(signals.size(), 3u);
	CHECK(signals[0].kind == Bookmark::Kind::Demodulator);
	CHECK_EQUAL(signals[0].demodulatorType, "radio");
	CHECK_EQUAL(signals[0].name, "one");
	CHECK_EQUAL(signals[0].description, "Radio · USB");
	CHECK_EQUAL(signals[0].band.center, 14'200'000.5);
	CHECK_EQUAL(signals[0].band.lowEdge, 300);
	CHECK_EQUAL(signals[0].band.highEdge, 2700);
	CHECK_EQUAL(signals[0].band.Needed().Width(), 2400);
	CHECK_EQUAL(signals[0].state, R"({"mode":"usb"})");
	CHECK(signals[1].kind == Bookmark::Kind::Baseband);
	CHECK_EQUAL(signals[1].band.center, -5e6);
	CHECK(signals[1].state.empty());
	CHECK(signals[2].kind == Bookmark::Kind::Slice);
	CHECK_EQUAL(signals[2].name, "\"three\"\n");

	store.RenameSignal(1, "zwei");
	CHECK_EQUAL(Names(afterACrash().Signals()), "one zwei \"three\"\n");
	store.RemoveSignal(0);
	CHECK_EQUAL(Names(afterACrash().Signals()), "zwei \"three\"\n");
}

TEST(BookmarksKnowHowMuchOfTheirBandIsNeeded)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Path() / "bookmarks.json";
	BookmarkStore store(path);
	Bookmark signal = MakeSignal("satellite");
	signal.band = {.center = 1701.3e6, .lowEdge = -1.87e6, .highEdge = 1.87e6, .neededReach = 1.1e6};
	store.Add(signal);
	BookmarkStore loaded(path);
	CHECK(loaded.Load().empty());
	CHECK_EQUAL(loaded.Signals()[0].band.neededReach, 1.1e6);
	CHECK_EQUAL(loaded.Signals()[0].band.Width(), 3.74e6);
}

TEST(PlacesBelongToTheirRecording)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path path = folder.Path() / "bookmarks.json";
	BookmarkStore store(path);
	CHECK(store.Places(kRecording).empty());
	// In the order of the recording
	CHECK_EQUAL(store.Add(kRecording, {0.5, "middle"}), 0u);
	CHECK_EQUAL(store.Add(kRecording, {0.75, "late"}), 1u);
	CHECK_EQUAL(store.Add(kRecording, {0.25, "early"}), 0u);
	// After one at the same place
	CHECK_EQUAL(store.Add(kRecording, {0.5, "again"}), 2u);
	CHECK_EQUAL(store.Add("other", {0.1, "elsewhere"}), 0u);
	store.RenamePlace(kRecording, 3, "end");

	BookmarkStore loaded(path);
	CHECK(loaded.Load().empty());
	CHECK_EQUAL(Names(loaded.Places(kRecording)), "early middle again end");
	CHECK_EQUAL(loaded.Places(kRecording)[0].position, 0.25);
	CHECK_EQUAL(Names(loaded.Places("other")), "elsewhere");
	CHECK(loaded.Signals().empty());

	store.RemovePlace(kRecording, 1);
	CHECK_EQUAL(Names(store.Places(kRecording)), "early again end");
	store.RemovePlace("other", 0);
	CHECK(store.Places("other").empty());
	// Nothing is left of the recording
	CHECK(!io::ReadTextFile(path, "It")->contains("other"));
}

TEST(DamagedBookmarksDoNotTakeTheOthersWithThem)
{
	const test::TemporaryFolder folder;
	BookmarkStore store(folder.Write("bookmarks.json", R"({
		"version": 2,
		"signals": [
			{"kind": "baseband", "name": "a", "center": 1e300, "lowEdge": -1e300, "color": 5},
			{"kind": "something new", "name": "b"},
			{"kind": "demodulator", "name": 5},
			7,
			{"kind": "slice", "name": "c", "settings": {"width": [1, 2]}}
		],
		"places": [
			{"recording": "x", "bookmarks": [
				{"position": 3, "name": "e"}, {"position": -1, "name": "d"}, {"position": "start"}]},
			{"recording": 5},
			{"recording": "empty"}
		]})"));
	CHECK_EQUAL(store.Load().size(), 5u);
	CHECK_EQUAL(Names(store.Signals()), "a c");
	CHECK_EQUAL(store.Signals()[0].band.center, 99'999'999'999);
	CHECK_EQUAL(store.Signals()[0].band.lowEdge, -99'999'999'999);
	CHECK_EQUAL(store.Signals()[1].state, R"({"width":[1,2]})");
	CHECK_EQUAL(Names(store.Places("x")), "d e");
	CHECK_EQUAL(store.Places("x")[0].position, 0);
	CHECK_EQUAL(store.Places("x")[1].position, 1);

	for (const char* const text : {"", "{", "[]", "5", R"({"signals": 5})"})
	{
		BookmarkStore damaged(folder.Write("damaged.json", text));
		CHECK_EQUAL(damaged.Load().size(), 1u);
		CHECK(damaged.Signals().empty());
	}
}

TEST(BookmarksTellWhyTheyCanNotBeSaved)
{
	const test::TemporaryFolder folder;
	// A folder can't be replaced by a file
	const std::filesystem::path path = folder.Path() / "bookmarks.json";
	std::filesystem::create_directory(path);
	BookmarkStore store(path);
	store.Add(MakeSignal("one"));
	CHECK(!store.SaveError().empty());
	CHECK_EQUAL(store.Signals().size(), 1u);
	// The next change saves this one too
	std::filesystem::remove(path);
	store.RenameSignal(0, "two");
	CHECK(store.SaveError().empty());
	BookmarkStore loaded(path);
	loaded.Load();
	CHECK_EQUAL(Names(loaded.Signals()), "two");
}
