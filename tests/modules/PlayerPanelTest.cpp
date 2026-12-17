// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerPanel.hpp"
#include "support/ImGuiTester.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

struct PlayerPanelTester
{
	modules::PlayerSource source;
	modules::PlayerPanel panel{source};
	test::ImGuiTester gui{[this]
	{
		source.Update();
		panel.DrawBody();
	}};
};

TEST(PlayerPanelDescribesTheFile)
{
	const test::TemporaryFolder folder;
	folder.Write("band.sigmf-data", std::string(4000, '\0'));
	const std::filesystem::path file = folder.Write("band.sigmf-meta", R"({
		"global": {"core:datatype": "ci16_le", "core:sample_rate": 2400000},
		"captures": [{"core:sample_start": 0, "core:frequency": 98.7e6}]})");
	PlayerPanelTester tester;
	CHECK_EQUAL(tester.panel.Summary(), "no file");
	CHECK(!tester.gui.ReadText().contains("MS/s"));

	tester.source.OpenFile(file);
	CHECK_EQUAL(tester.panel.Summary(), "band.sigmf-meta");
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("band.sigmf-meta"));
	CHECK(text.contains("ci16 · 2.4 MS/s · centre 98.700 MHz"));

	tester.source.OpenFile(folder.Path() / "missing.sigmf-meta");
	CHECK_EQUAL(tester.panel.Summary(), "missing.sigmf-meta");
	CHECK(tester.gui.ReadText().contains(tester.source.GetStatus().error.CString()));
	CHECK(!tester.source.GetStatus().error.IsEmpty());
}

TEST(PlayerPanelSetsDecimationAndLoop)
{
	PlayerPanelTester tester;
	const std::vector<ImVec2> controls = tester.gui.FindControls({100, 0}, {100, 200});
	CHECK_EQUAL(controls.size(), 2u);
	const std::vector<ImVec2> keys = tester.gui.FindControls({84, controls[0].y}, {400, controls[0].y});
	CHECK_EQUAL(1 << (keys.size() - 1), modules::PlayerSource::kMaxDecimation);
	tester.gui.Click(keys[3]);
	CHECK_EQUAL(tester.source.Settings().decimation, 8);
	CHECK(tester.source.Settings().loop);
	tester.gui.Click(controls[1]);
	CHECK(!tester.source.Settings().loop);
	tester.gui.Click(controls[1]);
	CHECK(tester.source.Settings().loop);
	CHECK_EQUAL(tester.source.Settings().decimation, 8);
}
