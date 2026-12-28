// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspyPanel.hpp"
#include "support/FakeAirspy.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/Form.hpp>

using namespace std::chrono_literals;
using modules::AirspyGainMode;
using modules::AirspySettings;

static const std::string kAirspyPanelSerial = "744c60c821534d4f";

// Draws either the window's content or that of the cog's popover
struct AirspyPanelTester
{
	static constexpr float kLeft = modules::kPanelControlColumn;
	// Of a slider that has the whole row
	static constexpr float kLeftEnd = kLeft + 10;
	static constexpr float kRightEnd = 336;

	const AirspySettings& Settings() const { return source.Settings(); }

	// In the order from the top. They go through the first key of a row.
	std::vector<ImVec2> ControlsFromTheTop() { return gui.FindControls({kLeft + 20, 0}, {kLeft + 20, 400}); }
	std::vector<ImVec2> ControlsBeside(ImVec2 first) { return gui.FindControls({0, first.y}, {400, first.y}); }
	std::vector<ImVec2> GainModeKeys() { return ControlsBeside(ControlsFromTheTop().at(0)); }
	void PickGainMode(int index) { gui.Click(GainModeKeys().at(static_cast<size_t>(index))); }

	void WaitForFirmware()
	{
		for (int round = 0; round < 5000 && source.Report().firmware.IsEmpty(); ++round)
		{
			gui.Frame();
			std::this_thread::sleep_for(1ms);
		}
	}

	test::AirspyDesk desk{{kAirspyPanelSerial}};
	modules::AirspyControl control{std::make_unique<test::FakeAirspyLibrary>(desk), 20ms};
	modules::AirspySource source{control, kAirspyPanelSerial};
	modules::AirspyPanel panel{source};
	bool isSettings = false;
	float width = 330;
	test::ImGuiTester gui{[this]
	{
		source.Update();
		ImGui::BeginChild("panel", ImVec2(width, 500));
		bevel::Form::PushStyle();
		if (isSettings)
			panel.DrawSettings();
		else
			panel.DrawBody();
		bevel::Form::PopStyle();
		ImGui::EndChild();
	}};
};

// With a preset
enum AirspyPresetControl
{
	kGainMode,
	kLevel,
	kPresetBiasTee,
	kPresetRate,
	kPresetDecimation,
	kPresetFilter,
	kPresetControlCount
};

// In the manual mode
enum AirspyManualControl
{
	kLna = 1,
	kMixer,
	kVga,
	kManualBiasTee,
	kManualRate,
	kManualDecimation,
	kManualFilter,
	kManualControlCount
};

TEST(AirspyPanelSetsTheLevelOfAPreset)
{
	AirspyPanelTester tester;
	std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	CHECK_EQUAL(controls.size(), static_cast<size_t>(kPresetControlCount));
	CHECK(tester.panel.Summary().empty());
	AirspySettings expected = tester.Settings();
	CHECK(expected.gainMode == AirspyGainMode::Sensitive);

	tester.gui.Click({AirspyPanelTester::kRightEnd, controls[kLevel].y});
	expected.gainLevel = 21;
	CHECK(tester.Settings() == expected);
	tester.PickGainMode(1);
	expected.gainMode = AirspyGainMode::Linear;
	CHECK(tester.Settings() == expected);
	// The level is the same one in both
	tester.gui.Click({AirspyPanelTester::kLeftEnd, controls[kLevel].y});
	expected.gainLevel = 0;
	CHECK(tester.Settings() == expected);
	tester.PickGainMode(0);
	expected.gainMode = AirspyGainMode::Sensitive;
	CHECK(tester.Settings() == expected);
}

TEST(AirspyPanelExplainsTheGainModes)
{
	AirspyPanelTester tester;
	const std::vector<ImVec2> keys = tester.GainModeKeys();
	CHECK_EQUAL(keys.size(), 3u);
	const char* const hints[] = {"For weak signals", "For strong signals nearby", "Each stage by hand"};
	for (size_t index = 0; index < keys.size(); ++index)
	{
		tester.gui.MoveTo(keys[index]);
		CHECK(tester.gui.ReadText().contains(hints[index]));
	}
}

TEST(AirspyPanelSetsEachStageByHand)
{
	AirspyPanelTester tester;
	tester.PickGainMode(2);
	// It goes on from what the preset had
	AirspySettings expected = tester.Settings();
	CHECK(expected.gainMode == AirspyGainMode::Manual);
	CHECK(expected.manualGains == modules::AirspyGainsOf(AirspySettings()));

	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	CHECK_EQUAL(controls.size(), static_cast<size_t>(kManualControlCount));
	const ImVec2 automaticLna = tester.ControlsBeside(controls[kLna]).at(1);
	const float sliderEnd = automaticLna.x - 36; // half of the key and the gap before it, and a little of the slider
	const std::pair<int, int*> stages[] = {
		{kLna, &expected.manualGains.lna},
		{kMixer, &expected.manualGains.mixer},
		{kVga, &expected.manualGains.vga},
	};
	const int highest[] = {14, 15, 15};
	for (size_t index = 0; index < std::size(stages); ++index)
	{
		const auto& [control, gain] = stages[index];
		tester.gui.Click({AirspyPanelTester::kLeftEnd, controls[static_cast<size_t>(control)].y});
		*gain = 0;
		CHECK(tester.Settings() == expected);
		tester.gui.Click({sliderEnd, controls[static_cast<size_t>(control)].y});
		*gain = highest[index];
		CHECK(tester.Settings() == expected);
	}
	// The key that is on already doesn't begin again
	tester.gui.Click({AirspyPanelTester::kLeftEnd, controls[kMixer].y});
	expected.manualGains.mixer = 0;
	tester.PickGainMode(2);
	CHECK(tester.Settings() == expected);
}

TEST(AirspyPanelLetsTheTunerSetAStage)
{
	AirspyPanelTester tester;
	tester.PickGainMode(2);
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	const std::vector<ImVec2> lnaRow = tester.ControlsBeside(controls[kLna]);
	const std::vector<ImVec2> mixerRow = tester.ControlsBeside(controls[kMixer]);
	CHECK_EQUAL(lnaRow.size(), 2u);
	CHECK_EQUAL(mixerRow.size(), 2u);
	CHECK_EQUAL(lnaRow[1].x, mixerRow[1].x);
	// The VGA has no key, and its slider is still as long as the others
	const std::vector<ImVec2> vgaRow = tester.ControlsBeside(controls[kVga]);
	CHECK_EQUAL(vgaRow.size(), 1u);
	CHECK_EQUAL(vgaRow[0].x, lnaRow[0].x);

	AirspySettings expected = tester.Settings();
	tester.gui.Click(lnaRow[1]);
	expected.isLnaAutomatic = true;
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.ReadText().contains("The tuner sets this stage by itself"));
	CHECK(!tester.gui.CanUse(lnaRow[0]));
	CHECK(tester.gui.CanUse(mixerRow[0]));
	tester.gui.Click(mixerRow[1]);
	expected.isMixerAutomatic = true;
	CHECK(tester.Settings() == expected);
	CHECK(!tester.gui.CanUse(mixerRow[0]));
	tester.gui.Click(lnaRow[1]);
	expected.isLnaAutomatic = false;
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.CanUse(lnaRow[0]));
}

TEST(AirspyPanelHasAllKeysInTheNarrowestSidebar)
{
	AirspyPanelTester tester;
	// What is left beside the scroll bar
	tester.width = modules::kPanelControlColumn + 182;
	tester.gui.Frame();
	const std::vector<ImVec2> keys = tester.GainModeKeys();
	CHECK_EQUAL(keys.size(), 3u);
	CHECK(keys[2].x < tester.width);
	tester.gui.Click(keys[2]);
	CHECK(tester.Settings().gainMode == AirspyGainMode::Manual);
	CHECK_EQUAL(tester.ControlsBeside(tester.ControlsFromTheTop().at(kLna)).size(), 2u);
	const std::vector<ImVec2> rates = tester.ControlsBeside(tester.ControlsFromTheTop().at(kManualRate));
	CHECK_EQUAL(rates.size(), 4u);
	CHECK(rates[3].x < tester.width);
	const std::vector<ImVec2> filter = tester.ControlsBeside(tester.ControlsFromTheTop().at(kManualFilter));
	CHECK_EQUAL(filter.size(), 2u);
	CHECK(filter[1].x < tester.width);
}

TEST(AirspyPanelWarnsOfOldFirmware)
{
	AirspyPanelTester tester{.desk{{kAirspyPanelSerial}, "1.0.0-rc6"}};
	tester.WaitForFirmware();
	for (const double rate : modules::kAirspySampleRates)
	{
		tester.source.SetSettings({.sampleRate = rate});
		CHECK_EQUAL(tester.panel.Warning(), rate == 12e6 || rate == 6e6 ? "firmware too old" : "");
	}
}

TEST(AirspyPanelHasNoWarningWithNewFirmware)
{
	AirspyPanelTester tester;
	// Also before the version is known
	tester.source.SetSettings({.sampleRate = 12e6});
	CHECK(tester.panel.Warning().empty());
	tester.WaitForFirmware();
	CHECK(tester.panel.Warning().empty());
}

TEST(AirspyPanelSwitchesTheBiasTee)
{
	AirspyPanelTester tester;
	const std::vector<ImVec2> keys = tester.ControlsBeside(tester.ControlsFromTheTop().at(kPresetBiasTee));
	CHECK_EQUAL(keys.size(), 1u);
	AirspySettings expected = tester.Settings();
	CHECK(!expected.biasTee);
	tester.gui.Click(keys[0]);
	expected.biasTee = true;
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.ReadText().contains("Puts 4.5 V on the antenna port"));
	tester.gui.Click(keys[0]);
	expected.biasTee = false;
	CHECK(tester.Settings() == expected);
}

TEST(AirspyPanelSetsTheRateAndTheDecimation)
{
	AirspyPanelTester tester;
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	const std::vector<ImVec2> rates = tester.ControlsBeside(controls.at(kPresetRate));
	CHECK_EQUAL(rates.size(), 4u);
	CHECK(tester.gui.ReadText().contains("MS/s"));
	CHECK(tester.gui.ReadText().contains("Span 10 MHz, no decimation"));
	const double expectedRates[] = {12e6, 10e6, 6e6, 2.5e6};
	for (size_t index = 0; index < rates.size(); ++index)
	{
		tester.gui.Click(rates[index]);
		CHECK_EQUAL(tester.Settings().sampleRate, expectedRates[index]);
	}
	CHECK(tester.gui.ReadText().contains("Span 2.5 MHz, no decimation"));

	const std::vector<ImVec2> decimations = tester.ControlsBeside(controls.at(kPresetDecimation));
	CHECK_EQUAL(decimations.size(), 5u);
	for (size_t index = 0; index < decimations.size(); ++index)
	{
		tester.gui.Click(decimations[index]);
		CHECK_EQUAL(tester.Settings().decimation, 1 << index);
	}
	CHECK(tester.gui.ReadText().contains("Span 156.25 kHz · 156.25 kS/s to the DSP"));
	tester.gui.Click(rates[1]);
	CHECK_EQUAL(tester.Settings().sampleRate, 10e6);
}

TEST(AirspyPanelSetsTheFilter)
{
	AirspyPanelTester tester;
	const float y = tester.ControlsFromTheTop().at(kPresetFilter).y;
	const std::vector<ImVec2> row = tester.ControlsBeside({0, y});
	CHECK_EQUAL(row.size(), 2u);
	const ImVec2 slider = row[0];
	const ImVec2 automatic = row[1];
	const ImVec2 leftEnd = {AirspyPanelTester::kLeftEnd, y};
	const ImVec2 rightEnd = {automatic.x - 36, y}; // half of the key and the gap before it, and a little of the slider

	// The width that was chosen shows also while the slider can't be used
	AirspySettings expected = tester.Settings();
	CHECK_EQUAL(expected.filterWidth, 0.0);
	CHECK(!tester.gui.CanUse(slider));
	CHECK(tester.gui.ReadText().contains("9.4 MHz"));
	tester.gui.Click(leftEnd);
	CHECK(tester.Settings() == expected);
	// It goes on from there
	tester.gui.Click(automatic);
	expected.filterWidth = 9.4e6;
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.ReadText().contains("Chosen by the rate and the decimation"));
	CHECK(tester.gui.CanUse(slider));

	struct Ends
	{
		double rate;
		int decimation;
		double narrowest;
		double widest;
	};
	const Ends ends[] = {{12e6, 1, 6.0e6, 11.1e6}, {12e6, 4, 2.4e6, 11.1e6}, {10e6, 1, 5.8e6, 9.9e6},
		{10e6, 2, 3.4e6, 9.9e6}, {6e6, 1, 3.0e6, 6.0e6}, {2.5e6, 1, 2.1e6, 2.5e6}};
	for (const auto& [rate, decimation, narrowest, widest] : ends)
	{
		expected.sampleRate = rate;
		expected.decimation = decimation;
		tester.source.SetSettings(expected);
		tester.gui.Click(leftEnd);
		CHECK_EQUAL(tester.Settings().filterWidth, narrowest);
		tester.gui.Click(rightEnd);
		CHECK_EQUAL(tester.Settings().filterWidth, widest);
	}
	tester.gui.Click(automatic);
	expected.filterWidth = 0;
	CHECK(tester.Settings() == expected);
	CHECK(tester.gui.ReadText().contains("2.3 MHz"));
	CHECK(!tester.gui.CanUse(slider));
}

TEST(AirspyPanelKeepsTheFilterThatAnotherRateLacks)
{
	AirspyPanelTester tester;
	tester.source.SetSettings({.sampleRate = 10e6, .filterWidth = 9.9e6});
	const std::vector<ImVec2> rates = tester.ControlsBeside(tester.ControlsFromTheTop().at(kPresetRate));
	tester.gui.Click(rates.at(2));
	CHECK(tester.gui.ReadText().contains("6.0 MHz"));
	CHECK_EQUAL(tester.Settings().filterWidth, 9.9e6);
	tester.gui.Click(rates.at(1));
	CHECK(tester.gui.ReadText().contains("9.9 MHz"));
}

TEST(AirspyPanelChoosesTheFilterByTheDecimation)
{
	AirspyPanelTester tester;
	const std::vector<ImVec2> decimations = tester.ControlsBeside(tester.ControlsFromTheTop().at(kPresetDecimation));
	const char* const widths[] = {"9.4 MHz", "6.1 MHz", "3.5 MHz", "2.3 MHz", "2.1 MHz"};
	for (size_t index = 0; index < std::size(widths); ++index)
	{
		tester.gui.Click(decimations.at(index));
		CHECK(tester.gui.ReadText().contains(widths[index]));
		CHECK_EQUAL(tester.Settings().filterWidth, 0.0);
	}
}

TEST(AirspyPanelHasItsAutomaticKeysInOneColumn)
{
	AirspyPanelTester tester;
	tester.PickGainMode(2);
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	const std::vector<ImVec2> lnaRow = tester.ControlsBeside(controls.at(kLna));
	const std::vector<ImVec2> filterRow = tester.ControlsBeside(controls.at(kManualFilter));
	CHECK_EQUAL(filterRow.at(0).x, lnaRow.at(0).x);
	CHECK_EQUAL(filterRow.at(1).x, lnaRow.at(1).x);
}

TEST(AirspyPanelHasTheSettingsOfTheDevice)
{
	AirspyPanelTester tester;
	tester.isSettings = true;
	tester.WaitForFirmware();
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("…60c821534d4f"));
	CHECK(text.contains("fw 1.0.0-rc10-6"));

	const std::vector<ImVec2> fields = tester.gui.FindControls({140, 0}, {140, 400});
	CHECK_EQUAL(fields.size(), 2u); // the PPM, and the box for the spurs
	AirspySettings expected = tester.Settings();
	tester.gui.Click(fields[0]);
	tester.gui.Type("-12.5");
	expected.ppm = -12.5;
	CHECK(tester.Settings() == expected);

	// The PPM field is as wide as the panel, so it is the first one there
	const std::vector<ImVec2> buttons = tester.gui.FindControls({310, 0}, {310, 400});
	CHECK_EQUAL(buttons.size(), 2u);
	tester.gui.Click(buttons.back());
	CHECK(tester.Settings() == AirspySettings());
	CHECK(tester.gui.ReadText().contains("All settings of this Airspy back to their defaults"));
}

TEST(AirspyPanelSwitchesTheSpurSuppression)
{
	AirspyPanelTester tester;
	tester.isSettings = true;
	const float row = tester.gui.FindControls({140, 0}, {140, 400}).at(1).y;
	const ImVec2 box = tester.gui.FindControls({0, row}, {400, row}).at(0);
	const auto readHelp = [&]
	{
		// The mark is 8 px right of the box with its caption, and has a diameter of 16
		tester.gui.MoveTo({2 * box.x - modules::kSettingsControlColumn + 16, row});
		for (int i = 0; i < 60; ++i) // tooltips wait a moment
			tester.gui.Frame();
		return tester.gui.ReadText();
	};
	CHECK(tester.gui.ReadText().contains("Spurs"));

	AirspySettings expected = tester.Settings();
	CHECK(expected.suppressesSpurs);
	for (const bool isOn : {false, true, false})
	{
		tester.gui.Click(box);
		expected.suppressesSpurs = isOn;
		CHECK(tester.Settings() == expected);
	}
	CHECK(readHelp().contains("It learns them while it receives"));

	// A recording can go on, as the samples aren't interrupted
	tester.source.SetLock("Baseband");
	tester.gui.Click(box);
	CHECK(tester.Settings().suppressesSpurs);
	tester.source.SetLock("");

	// Greyed out where it can't work, but the setting stays
	tester.source.SetSettings({.sampleRate = 2.5e6});
	CHECK(!tester.gui.CanUse(box));
	tester.gui.Click(box);
	CHECK(tester.Settings() == AirspySettings{.sampleRate = 2.5e6});
	CHECK(readHelp().contains("The lines at 2.5 MS/s are of another kind"));

	tester.source.SetSettings({.suppressesSpurs = false});
	tester.gui.Click(tester.gui.FindControls({310, 0}, {310, 400}).back()); // Reset
	CHECK(tester.Settings() == AirspySettings());
}

TEST(AirspyPanelGreysOutWhatIsLocked)
{
	AirspyPanelTester tester;
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	tester.isSettings = true;
	tester.gui.Frame();
	const std::vector<ImVec2> fields = tester.gui.FindControls({140, 0}, {140, 400});
	const ImVec2 reset = tester.gui.FindControls({310, 0}, {310, 400}).at(1);
	tester.isSettings = false;
	const std::vector<ImVec2> filter = tester.ControlsBeside(controls.at(kPresetFilter));
	tester.gui.Click(filter.at(1)); // Auto off, so that only the lock can grey out the slider
	for (const bool isLocked : {false, true})
	{
		tester.source.SetLock(isLocked ? "Baseband" : "");
		tester.isSettings = false;
		CHECK_EQUAL(tester.gui.CanUse(filter.at(1)), !isLocked);
		for (const int control : {kPresetRate, kPresetDecimation, kPresetFilter})
			CHECK_EQUAL(tester.gui.CanUse(controls.at(static_cast<size_t>(control))), !isLocked);
		for (const int control : {kGainMode, kLevel, kPresetBiasTee})
			CHECK(tester.gui.CanUse(controls.at(static_cast<size_t>(control))));
		CHECK_EQUAL(tester.gui.ReadText().contains("Locked while Baseband records"), isLocked);
		tester.isSettings = true;
		for (const ImVec2 control : {fields.at(0), reset})
			CHECK_EQUAL(tester.gui.CanUse(control), !isLocked);
	}
}
