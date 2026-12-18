// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/Test.hpp"
#include "ui/ViewState.hpp"

#include <array>
#include <limits>

using ui::ViewState;

TEST(ViewStateComesBackFromJson)
{
	const ViewState state = {
		.theme = "Daylight",
		.display = {
			.spectrum = {
				.transform = {.size = 65536, .window = dsp::WindowFunction::FlatTop, .lineRate = 50},
				.averagedLines = 8,
				.linesPerRow = 4,
			},
			.palette = 2,
			.refreshesPerFrame = 3,
		},
		.minDb = -110,
		.maxDb = -35,
		.spectrumShare = 0.437f,
		.sidebar = {
			.width = 412.6667f,
			.isFolded = true,
			.isSourceOpen = false,
			.areDemodulatorsOpen = {true, false, true},
			.isRecorderOpen = false,
		},
	};
	const std::string json = ui::ViewStateToJson(state);
	const std::expected<ViewState, std::string> loaded = ui::ViewStateFromJson(json);
	CHECK(loaded.has_value());
	CHECK_EQUAL(loaded->theme, "Daylight");
	CHECK(loaded->display == state.display);
	CHECK_EQUAL(loaded->minDb, -110);
	CHECK_EQUAL(loaded->maxDb, -35);
	CHECK_EQUAL(loaded->spectrumShare, 0.437f);
	CHECK_EQUAL(loaded->sidebar.width, 412.6667f);
	CHECK(loaded->sidebar.isFolded);
	CHECK(!loaded->sidebar.isSourceOpen);
	CHECK((loaded->sidebar.areDemodulatorsOpen == std::vector<bool>{true, false, true}));
	CHECK(!loaded->sidebar.isRecorderOpen);
	// Where the order may change, the file has names
	CHECK(json.contains(R"("window":"flatTop")"));
	CHECK(!json.contains(R"("palette":2)"));
}

TEST(ViewStateHasDefaultsForWhatIsMissing)
{
	const std::expected<ViewState, std::string> loaded =
		ui::ViewStateFromJson(R"({"version": 9, "palette": "Infrared", "spectrum": {"averagedLines": 2}, "new": []})");
	CHECK(loaded.has_value());
	const ViewState defaults;
	ui::DisplaySettings display = defaults.display;
	display.spectrum.averagedLines = 2;
	CHECK(loaded->display == display);
	CHECK_EQUAL(loaded->minDb, defaults.minDb);
	CHECK_EQUAL(loaded->maxDb, defaults.maxDb);
	CHECK_EQUAL(loaded->spectrumShare, defaults.spectrumShare);
	CHECK(loaded->sidebar.isSourceOpen);
	CHECK(!loaded->sidebar.isFolded);

	constexpr std::array<std::string_view, 4> kTexts = {
		"", "[1]", R"({"theme": 4})", R"({"spectrum": {"transform": {"window": "square"}}})"};
	for (const std::string_view text : kTexts)
		CHECK(!ui::ViewStateFromJson(text));
}

TEST(DisplaySettingsDropWhatThePopoverDoesNotOffer)
{
	const ui::DisplaySettings defaults;
	constexpr int kHuge = std::numeric_limits<int>::max();
	constexpr int kNegative = std::numeric_limits<int>::min();
	for (const int value : {kNegative, -1, 0, 3, 7, 12345, 1 << 19, 1 << 30, kHuge})
	{
		ui::DisplaySettings settings{
			.spectrum = {
				.transform = {.size = value, .window = dsp::WindowFunction::Hann, .lineRate = value},
				.averagedLines = value,
				.linesPerRow = value,
			},
			.palette = value == 0 || value == 3 ? -5 : value,
			.refreshesPerFrame = value == 3 ? 0 : value,
		};
		settings.Validate();
		// The window is one of its names, or it couldn't have been read
		CHECK(settings.spectrum.transform.window == dsp::WindowFunction::Hann);
		settings.spectrum.transform.window = defaults.spectrum.transform.window;
		CHECK(settings == defaults);
	}
	ui::DisplaySettings offered{
		.spectrum = {.transform = {.size = 1 << 18, .lineRate = 100}, .averagedLines = 1, .linesPerRow = 8},
		.palette = 1,
		.refreshesPerFrame = 4,
	};
	const ui::DisplaySettings before = offered;
	offered.Validate();
	CHECK(offered == before);
}
