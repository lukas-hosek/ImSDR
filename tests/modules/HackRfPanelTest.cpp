// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfPanel.hpp"
#include "support/FakeHackRf.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

using namespace std::chrono_literals;
using modules::HackRfSettings;

static const std::string kSerial = "0000000000000000457863dc2b5a";

// Draws either the window's content or that of the cog's popover
struct HackRfPanelTester
{
	// In the order from the top
	enum BodyControl
	{
		kLna,
		kVga,
		kSwitches,
		kCorrections,
		kRate,
		kFilter,
		kDecimation,
		kBodyControlCount
	};

	// Of the sliders' tracks
	static constexpr float kLeftEnd = modules::kPanelControlColumn + 10;
	static constexpr float kRightEnd = 336;

	const HackRfSettings& Settings() const { return source.Settings(); }

	std::vector<ImVec2> ControlsFromTheTop() { return gui.FindControls({140, 0}, {140, 400}); }
	std::vector<ImVec2> KeysBeside(ImVec2 first) { return gui.FindControls({modules::kPanelControlColumn, first.y}, {400, first.y}); }

	test::HackRfDesk desk{{kSerial}};
	modules::HackRfControl control{std::make_unique<test::FakeHackRfLibrary>(desk), 20ms};
	modules::HackRfSource source{control, kSerial};
	modules::HackRfPanel panel{source};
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

TEST(HackRfPanelSetsTheGains)
{
	HackRfPanelTester tester;
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	CHECK_EQUAL(controls.size(), static_cast<size_t>(HackRfPanelTester::kBodyControlCount));
	const HackRfSettings before = tester.Settings();

	tester.gui.Click({HackRfPanelTester::kRightEnd, controls[HackRfPanelTester::kLna].y});
	CHECK_EQUAL(tester.Settings().lnaGain, 40);
	tester.gui.Click({HackRfPanelTester::kLeftEnd, controls[HackRfPanelTester::kLna].y});
	CHECK_EQUAL(tester.Settings().lnaGain, 0);
	tester.gui.Click({HackRfPanelTester::kRightEnd, controls[HackRfPanelTester::kVga].y});
	CHECK_EQUAL(tester.Settings().vgaGain, 62);
	tester.gui.Click({HackRfPanelTester::kLeftEnd, controls[HackRfPanelTester::kVga].y});
	CHECK_EQUAL(tester.Settings().vgaGain, 0);
	CHECK_EQUAL(tester.panel.Summary(), "LNA 0 · VGA 0 · 8 MS/s");

	HackRfSettings expected = before;
	expected.lnaGain = 0;
	expected.vgaGain = 0;
	CHECK(tester.Settings() == expected);
}

TEST(HackRfPanelHasAKeyForEachSwitch)
{
	HackRfPanelTester tester;
	const std::vector<ImVec2> keys =
		tester.KeysBeside(tester.ControlsFromTheTop()[HackRfPanelTester::kSwitches]);
	CHECK_EQUAL(keys.size(), 2u);
	bool HackRfSettings::*const switches[] = {&HackRfSettings::preamp, &HackRfSettings::biasTee};
	for (size_t index = 0; index < keys.size(); ++index)
	{
		HackRfSettings expected = tester.Settings();
		expected.*switches[index] = !(expected.*switches[index]);
		tester.gui.Click(keys[index]);
		CHECK(tester.Settings() == expected);
		expected.*switches[index] = !(expected.*switches[index]);
		tester.gui.Click(keys[index]);
		CHECK(tester.Settings() == expected);
	}
}

TEST(HackRfPanelSwitchesTheCorrections)
{
	HackRfPanelTester tester;
	const std::vector<ImVec2> keys =
		tester.KeysBeside(tester.ControlsFromTheTop()[HackRfPanelTester::kCorrections]);
	CHECK_EQUAL(keys.size(), 2u);
	// The DC block is on at first, and the balancer off
	HackRfSettings expected = tester.Settings();
	CHECK(expected.corrections.dcBlock && !expected.corrections.iqBalancer);
	expected.corrections.dcBlock = false;
	tester.gui.Click(keys[0]);
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.ReadText().contains("Removes the DC spike"));
	expected.corrections.iqBalancer = true;
	tester.gui.Click(keys[1]);
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.ReadText().contains("Removes the mirror images"));
	expected.corrections.iqBalancer = false;
	tester.gui.Click(keys[1]);
	CHECK(tester.Settings() == expected);
}

TEST(HackRfPanelSetsTheRateAndTheDecimation)
{
	HackRfPanelTester tester;
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	tester.gui.Click({HackRfPanelTester::kRightEnd, controls[HackRfPanelTester::kRate].y});
	CHECK_EQUAL(tester.Settings().sampleRate, modules::kHackRfSampleRates.back());
	CHECK(tester.gui.ReadText().contains("Span 20 MHz, no decimation"));
	tester.gui.Click({HackRfPanelTester::kLeftEnd, controls[HackRfPanelTester::kRate].y});
	CHECK_EQUAL(tester.Settings().sampleRate, modules::kHackRfSampleRates.front());
	CHECK(tester.gui.ReadText().contains("Span 2 MHz, no decimation"));

	const std::vector<ImVec2> keys = tester.KeysBeside(controls[HackRfPanelTester::kDecimation]);
	CHECK_EQUAL(keys.size(), 5u);
	for (size_t index = 0; index < keys.size(); ++index)
	{
		tester.gui.Click(keys[index]);
		CHECK_EQUAL(tester.Settings().decimation, 1 << index);
	}
	CHECK(tester.gui.ReadText().contains("Span 125 kHz · 125 kS/s to the DSP"));
	// The key of the current one doesn't switch it off
	tester.gui.Click(keys.back());
	CHECK_EQUAL(tester.Settings().decimation, 16);
}

TEST(HackRfPanelSetsTheFilter)
{
	HackRfPanelTester tester;
	const ImVec2 field = tester.ControlsFromTheTop()[HackRfPanelTester::kFilter];
	// The list scrolls to the current one, so that the first and the second are in view
	const auto pick = [&tester, field](int row)
	{
		tester.gui.Click(field);
		const std::vector<ImVec2> rows = tester.gui.FindControls({140, field.y + 14}, {140, field.y + 110});
		tester.gui.Click(rows[static_cast<size_t>(row)]);
		CHECK(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
	};
	CHECK_EQUAL(tester.Settings().filterWidth, 0);
	pick(1);
	CHECK_EQUAL(tester.Settings().filterWidth, modules::kHackRfFilterWidths[0]);
	pick(2);
	CHECK_EQUAL(tester.Settings().filterWidth, modules::kHackRfFilterWidths[1]);
	pick(0);
	CHECK_EQUAL(tester.Settings().filterWidth, 0);
}

TEST(HackRfPanelShowsTheDevice)
{
	HackRfPanelTester tester;
	tester.isSettings = true;
	for (int round = 0; round < 5000 && tester.source.Report().firmware.IsEmpty(); ++round)
	{
		tester.gui.Frame();
		std::this_thread::sleep_for(1ms);
	}
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("…457863dc2b5a"));
	CHECK(!text.contains("0457863dc2b5a"));
	// Known as soon as the device is plugged in, not only once it receives
	CHECK(text.contains("CLKIN"));
	CHECK(text.contains("fw 2026.01.1"));
}

TEST(HackRfPanelSetsPpmAndResetsEverything)
{
	HackRfPanelTester tester;
	tester.isSettings = true;
	const std::vector<ImVec2> fields = tester.gui.FindControls({140, 0}, {140, 400});
	CHECK_EQUAL(fields.size(), 1u);
	tester.gui.Click(fields[0]);
	tester.gui.Type("-12.5");
	CHECK_EQUAL(tester.Settings().ppm, -12.5);
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(tester.Settings().ppm, -12.5);
	tester.gui.Click(fields[0]);
	tester.gui.Type("1000");
	CHECK_EQUAL(tester.Settings().ppm, modules::kHackRfMaxPpm);

	HackRfSettings settings = tester.Settings();
	settings.lnaGain = 8;
	settings.vgaGain = 10;
	settings.preamp = true;
	settings.corrections = {.iqBalancer = true};
	settings.sampleRate = 4e6;
	settings.filterWidth = modules::kHackRfFilterWidths[0];
	settings.decimation = 4;
	tester.source.SetSettings(settings);
	const std::vector<ImVec2> buttons = tester.gui.FindControls({310, 0}, {310, 400});
	CHECK_EQUAL(buttons.size(), 2u); // the number field is as wide as the panel
	tester.gui.Click(buttons.back());
	CHECK(tester.Settings() == HackRfSettings());
}

TEST(HackRfPanelGreysOutWhatIsLocked)
{
	HackRfPanelTester tester;
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	const ImVec2 decimationKey = tester.KeysBeside(controls[HackRfPanelTester::kDecimation]).at(2);
	const auto checkLocked = [&](bool isLocked)
	{
		for (const int control : {HackRfPanelTester::kRate, HackRfPanelTester::kFilter})
			CHECK_EQUAL(tester.gui.CanUse(controls[static_cast<size_t>(control)]), !isLocked);
		CHECK_EQUAL(tester.gui.CanUse(decimationKey), !isLocked);
		for (const int control : {HackRfPanelTester::kLna, HackRfPanelTester::kVga, HackRfPanelTester::kSwitches,
				 HackRfPanelTester::kCorrections})
			CHECK(tester.gui.CanUse(controls[static_cast<size_t>(control)]));
		CHECK_EQUAL(tester.gui.ReadText().contains("Locked while Baseband records"), isLocked);
	};
	checkLocked(false);
	tester.source.SetLock("Baseband");
	checkLocked(true);

	tester.isSettings = true;
	tester.source.SetLock("");
	const ImVec2 ppm = tester.gui.FindControls({140, 0}, {140, 400}).at(0);
	const ImVec2 reset = tester.gui.FindControls({310, 0}, {310, 400}).at(1);
	CHECK(tester.gui.CanUse(ppm));
	CHECK(tester.gui.CanUse(reset));
	tester.source.SetLock("Baseband");
	CHECK(!tester.gui.CanUse(ppm));
	CHECK(!tester.gui.CanUse(reset));
}
