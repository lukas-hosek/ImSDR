// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioPanel.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"

struct RadioPanelTester
{
	test::TestContext app;
	modules::RadioModule radio{app.context, 3};
	modules::RadioPanel panel{radio};
	bool showsSettings = false;
	test::ImGuiTester gui{[this]
	{
		radio.Update();
		if (showsSettings)
			panel.DrawSettings();
		else
			panel.DrawBody();
	}};
};

TEST(RadioPanelNamesTheRadio)
{
	RadioPanelTester tester;
	tester.radio.SetCenter(98.7e6, {});
	CHECK_EQUAL(tester.panel.Title(), "RADIO 3");
	CHECK_EQUAL(tester.panel.Summary(), "98.700 WFM");
}

TEST(RadioPanelSetsFilterAndVolume)
{
	RadioPanelTester tester;
	const std::vector<ImVec2> rows = tester.gui.FindControls({100, 0}, {100, 200});
	CHECK_EQUAL(rows.size(), 2u);
	const std::vector<ImVec2> keys = tester.gui.FindControls({84, rows[0].y}, {400, rows[0].y});
	CHECK_EQUAL(keys.size(), modules::kWfmFilterWidths.size());
	for (size_t i = 0; i < keys.size(); ++i)
	{
		tester.gui.Click(keys[i]);
		CHECK_EQUAL(tester.radio.Settings().wfm.filterWidth, modules::kWfmFilterWidths[i]);
	}

	// From one end of the slider to the other
	const ImVec2 left(90, rows[1].y);
	const ImVec2 right(ImGui::GetIO().DisplaySize.x - 12, rows[1].y);
	tester.gui.Click(left);
	CHECK_EQUAL(tester.radio.Settings().volume, 0.0f);
	tester.gui.Click(right);
	CHECK_EQUAL(tester.radio.Settings().volume, 1.0f);
	tester.gui.Click((left + right) * 0.5f);
	CHECK_NEAR(tester.radio.Settings().volume, 0.5, 0.02);
	CHECK_EQUAL(tester.radio.Settings().wfm.filterWidth, 250'000.0);
}

TEST(RadioSettingsChangeDeEmphasis)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	const std::vector<ImVec2> rows = tester.gui.FindControls({120, 0}, {120, 200});
	CHECK_EQUAL(rows.size(), 1u);
	const std::vector<ImVec2> keys = tester.gui.FindControls({110, rows[0].y}, {400, rows[0].y});
	CHECK_EQUAL(keys.size(), modules::kWfmDeEmphases.size());
	for (size_t i = 0; i < keys.size(); ++i)
	{
		tester.gui.Click(keys[i]);
		CHECK_EQUAL(tester.radio.Settings().wfm.deEmphasis, modules::kWfmDeEmphases[i]);
	}

	// The mark behind the keys explains them
	CHECK(!tester.gui.ReadText().contains("South Korea"));
	tester.gui.MoveTo({keys.back().x + 45, rows[0].y});
	for (int i = 0; i < 60; ++i)
		tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("South Korea"));

	tester.radio.SetSettings({.wfm = {.filterWidth = 150'000, .deEmphasis = 75}, .label = "Kitchen", .volume = 0.2f});
	const float buttonX = ImGui::GetIO().DisplaySize.x - 20;
	const std::vector<ImVec2> buttons = tester.gui.FindControls({buttonX, 0}, {buttonX, 200});
	CHECK_EQUAL(buttons.size(), 1u);
	tester.gui.Click(buttons[0]);
	// Only what belongs to the mode
	CHECK(tester.radio.Settings() == (modules::RadioSettings{.label = "Kitchen", .volume = 0.2f}));
}
