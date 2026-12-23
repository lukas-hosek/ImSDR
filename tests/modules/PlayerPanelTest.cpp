// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerPanel.hpp"
#include "support/FakePanelHost.hpp"
#include "support/ImGuiTester.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"

#include <format>

// Draws either the window's content or that of the cog's popover
struct PlayerPanelTester
{
	std::vector<ImVec2> KeysBeside(ImVec2 first)
	{
		return gui.FindControls({modules::kPanelControlColumn, first.y}, {400, first.y});
	}

	modules::PlayerSource source;
	test::FakePanelHost host;
	modules::PlayerPanel panel{source, host};
	bool isSettings = false;
	test::ImGuiTester gui{[this]
	{
		source.Update();
		ImGui::BeginChild("panel", ImVec2(330, 500));
		if (isSettings)
			panel.DrawSettings();
		else
			panel.DrawBody();
		ImGui::EndChild();
	}};
};

static std::filesystem::path WriteBand(const test::TemporaryFolder& folder, std::string_view description = {})
{
	folder.Write("band.sigmf-data", std::string(4000, '\0'));
	return folder.Write("band.sigmf-meta", std::format(R"({{
		"global": {{"core:datatype": "ci16_le", "core:sample_rate": 2400000, "core:description": "{}"}},
		"captures": [{{"core:sample_start": 0, "core:frequency": 98.7e6}}]}})", description));
}

TEST(PlayerPanelDescribesTheFile)
{
	const test::TemporaryFolder folder;
	const std::filesystem::path file = WriteBand(folder);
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
	const std::vector<ImVec2> controls = tester.gui.FindControls({110, 0}, {110, 200});
	CHECK_EQUAL(controls.size(), 3u);
	const std::vector<ImVec2> keys = tester.KeysBeside(controls[1]);
	CHECK_EQUAL(1 << (keys.size() - 1), modules::PlayerSource::kMaxDecimation);
	tester.gui.Click(keys[3]);
	CHECK_EQUAL(tester.source.Settings().decimation, 8);
	CHECK(tester.source.Settings().loop);
	tester.gui.Click(controls[2]);
	CHECK(!tester.source.Settings().loop);
	tester.gui.Click(controls[2]);
	CHECK(tester.source.Settings().loop);
	CHECK_EQUAL(tester.source.Settings().decimation, 8);
}

TEST(PlayerPanelSwitchesTheCorrections)
{
	const test::TemporaryFolder folder;
	PlayerPanelTester tester;
	tester.source.OpenFile(WriteBand(folder, "HackRF One, LNA 8 dB, VGA 26 dB"));
	const std::vector<ImVec2> keys = tester.KeysBeside(tester.gui.FindControls({110, 25}, {110, 200}).at(0));
	CHECK_EQUAL(keys.size(), 2u);
	const auto corrections = [&tester] { return tester.source.Settings().corrections; };
	CHECK(corrections() == modules::IqCorrections());
	tester.gui.Click(keys[0]);
	CHECK((corrections() == modules::IqCorrections{.dcBlock = true}));
	tester.gui.Click(keys[1]);
	CHECK((corrections() == modules::IqCorrections{.dcBlock = true, .iqBalancer = true}));
	CHECK(tester.gui.ReadText().contains("Removes the mirror images"));

	// Every file starts without them
	tester.source.OpenFile(WriteBand(folder, "HackRF One, LNA 8 dB, VGA 26 dB, DC block, IQ balancer; decimated by 4"));
	CHECK(corrections() == modules::IqCorrections());
	tester.gui.Click(keys[1]);
	CHECK(corrections() == modules::IqCorrections());
	CHECK(tester.gui.ReadText().contains("The images were removed when it was recorded"));
	tester.gui.Click(keys[0]);
	CHECK((corrections() == modules::IqCorrections{.dcBlock = true}));
	CHECK(!tester.gui.ReadText().contains("images"));

	tester.source.OpenFile(WriteBand(folder, "HackRF One, LNA 8 dB, VGA 26 dB; cut out of a span of 8 MHz"));
	tester.gui.Click(keys[1]);
	CHECK(corrections() == modules::IqCorrections());
	CHECK(tester.gui.ReadText().contains("Not for a slice"));
	tester.source.Close();
}

TEST(PlayerPanelEditsTheValuesOfTheFile)
{
	const test::TemporaryFolder folder;
	PlayerPanelTester tester;
	tester.isSettings = true;
	// The format, the rate and the centre
	const std::vector<ImVec2> fields = tester.gui.FindControls({200, 0}, {200, 200});
	CHECK_EQUAL(fields.size(), 3u);
	// Without a file there is nothing to edit
	CHECK(tester.gui.ReadText().contains("No file"));
	tester.gui.Click(fields[1]);
	tester.gui.Type("1");
	CHECK(!tester.source.Settings().editedValues);

	tester.source.OpenFile(WriteBand(folder));
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("Rate { 2.4 }"));
	CHECK(text.contains("Centre { 98.7 }"));
	CHECK(text.contains("Read from .sigmf-meta"));
	tester.gui.Click(fields[0]);
	const std::vector<ImVec2> rows = tester.gui.FindControls({200, fields[0].y + 14}, {200, fields[0].y + 140});
	CHECK_EQUAL(rows.size(), 4u);
	// The one that it has already is no edit
	tester.gui.Click(rows[2]);
	CHECK(!tester.source.Settings().editedValues);
	tester.gui.Click(fields[0]);
	tester.gui.Click(rows[1]);
	CHECK((tester.source.Settings().editedValues == modules::FileValues{dsp::SampleFormat::Cu8, 2.4e6, 98.7e6}));
	CHECK(tester.gui.ReadText().contains("Changed here"));
	tester.gui.Click(fields[1]);
	tester.gui.Type("1.2");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.source.SampleRate(), 1.2e6);
	tester.gui.Click(fields[2]);
	tester.gui.Type("145.5");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.source.CenterFrequency(), 145.5e6);
	CHECK(tester.source.Metadata()->format == dsp::SampleFormat::Cu8);

	// A rate that is too low to be typed stays when another value is edited
	tester.source.OpenFile(folder.Write("250SPS_0Hz.cs16", std::string(4000, '\0')));
	tester.gui.Click(fields[2]);
	tester.gui.Type("0.0172");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK((tester.source.Settings().editedValues == modules::FileValues{dsp::SampleFormat::Ci16, 250, 17.2e3}));
	tester.gui.Click(fields[1]);
	tester.gui.Type("0.0001");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.source.SampleRate(), 1e3);

	const std::vector<ImVec2> buttons = tester.gui.FindControls({310, 0}, {310, 200});
	CHECK(tester.host.askedForFile == nullptr);
	tester.gui.Click(buttons.back());
	CHECK(tester.host.askedForFile == &tester.source);
	tester.source.Close();
}

TEST(PlayerPanelWarnsOfGuesses)
{
	const test::TemporaryFolder folder;
	const std::string samples(4000, '\0');
	PlayerPanelTester tester;
	tester.isSettings = true;
	const std::vector<ImVec2> fields = tester.gui.FindControls({200, 0}, {200, 200});
	CHECK_EQUAL(tester.panel.Warning(), "");

	tester.source.OpenFile(folder.Write("2026-04-18_08-42-10_6000000SPS_1701300000Hz.cs8", samples));
	CHECK_EQUAL(tester.panel.Warning(), "");
	CHECK(tester.gui.ReadText().contains("Read from the file's name"));
	tester.source.OpenFile(folder.Write("pass.cs8", samples));
	CHECK_EQUAL(tester.panel.Warning(), "Values are guesses");
	CHECK(tester.gui.ReadText().contains("Values are guesses"));

	// It goes with the first edit, and comes back with the file
	tester.gui.Click(fields[1]);
	tester.gui.Type("6");
	CHECK_EQUAL(tester.panel.Warning(), "");
	CHECK(tester.gui.ReadText().contains("Changed here"));
	tester.source.OpenFile(folder.Path() / "pass.cs8");
	CHECK_EQUAL(tester.panel.Warning(), "Values are guesses");
	tester.source.Close();
}

TEST(PlayerPanelGreysOutWhatIsLocked)
{
	const test::TemporaryFolder folder;
	PlayerPanelTester tester;
	tester.source.OpenFile(WriteBand(folder));
	const std::vector<ImVec2> controls = tester.gui.FindControls({110, 25}, {110, 200});
	CHECK_EQUAL(controls.size(), 3u);
	CHECK(!tester.gui.ReadText().contains("Locked"));
	tester.source.SetLock("Baseband");
	CHECK(tester.gui.CanUse(controls[0])); // Correct
	CHECK(!tester.gui.CanUse(controls[1])); // Decimate
	CHECK(tester.gui.CanUse(controls[2])); // Loop
	CHECK(tester.gui.ReadText().contains("Locked while Baseband records"));

	tester.isSettings = true;
	const std::vector<ImVec2> fields = tester.gui.FindControls({200, 0}, {200, 200});
	CHECK_EQUAL(fields.size(), 3u);
	const ImVec2 openButton = tester.gui.FindControls({310, 0}, {310, 200}).back();
	for (const ImVec2 field : fields)
		CHECK(!tester.gui.CanUse(field));
	CHECK(tester.gui.CanUse(openButton));
	tester.source.SetLock("");
	for (const ImVec2 field : fields)
		CHECK(tester.gui.CanUse(field));
	tester.source.Close();
}
