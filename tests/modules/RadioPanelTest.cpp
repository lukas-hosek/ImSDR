// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/ToneSquelch.hpp"
#include "modules/demods/radio/RadioPanel.hpp"
#include "support/FakePanelHost.hpp"
#include "support/ImGuiTester.hpp"
#include "support/RecordingRowsTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/TestStation.hpp"

#include <algorithm>
#include <chrono>
#include <thread>
#include <imgui.h>
#include <imgui_bevel/Style.hpp>

struct RadioPanelTester
{
	test::TestContext app;
	modules::RadioModule radio{app.context, 3};
	test::FakePanelHost host;
	modules::RadioPanel panel{radio, host};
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
	CHECK_EQUAL(tester.panel.Title(), "RADIO 3");
}

TEST(RadioPanelWarnsOfASpanThatIsTooNarrow)
{
	dsp::BlockPool pool(100 * sizeof(std::complex<float>));
	dsp::BlockStream stream;
	RadioPanelTester tester;
	tester.radio.SetInput(&stream);
	CHECK(tester.panel.Warning().empty());
	stream.BeginRun({.sampleRate = 125'000, .maxBlockSamples = 100}, pool);
	for (int i = 0; i < 2000 && !tester.radio.IsSpanTooNarrow(); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	CHECK_EQUAL(tester.panel.Warning(), "span too narrow");
	// A narrower mode fits
	tester.radio.SetSettings({.mode = modules::RadioMode::Nfm});
	CHECK(tester.panel.Warning().empty());
	stream.EndRun(dsp::RunEnd::Stopped);
	stream.ReleaseRun();
}

// The rows of the window, the same in every mode: mode, filter, squelch and volume. The meter isn't a control.
static std::vector<ImVec2> FindRows(RadioPanelTester& tester)
{
	const std::vector<ImVec2> rows = tester.gui.FindControls({110, 0}, {110, 300});
	CHECK_EQUAL(rows.size(), 4u);
	return rows;
}

static std::vector<ImVec2> FindKeys(RadioPanelTester& tester, ImVec2 row)
{
	return tester.gui.FindControls({0, row.y}, {600, row.y});
}

TEST(RadioPanelSwitchesModes)
{
	RadioPanelTester tester;
	const std::vector<ImVec2> keys = FindKeys(tester, FindRows(tester)[0]);
	CHECK_EQUAL(keys.size(), modules::kRadioModes.size());
	for (size_t i = 0; i < keys.size(); ++i)
	{
		tester.gui.Click(keys[i]);
		CHECK(tester.radio.Settings().mode == modules::kRadioModes[i]);
	}
}

// The mode keys are the only row without a label, and begin at the left edge
TEST(RadioPanelHasTheModeKeysAcrossTheWindow)
{
	RadioPanelTester tester;
	const std::vector<ImVec2> rows = FindRows(tester);
	CHECK(FindKeys(tester, rows[0])[0].x < FindKeys(tester, rows[1])[0].x - 50);
}

// Whether a key looks pressed, after the mouse has left it. Next to its text, which is in the middle.
static bool LooksOn(RadioPanelTester& tester, const std::vector<ImVec2>& keys, size_t index)
{
	tester.gui.MoveTo({0, 0});
	const float spacing = keys[1].x - keys[0].x;
	return tester.gui.ColorAt({keys[index].x - 0.4f * spacing, keys[index].y}) == bevel::GetStyle().colors.keyFaceOn;
}

TEST(RadioPanelShowsWhichKeysAreOn)
{
	RadioPanelTester tester;
	tester.radio.SetSettings({.mode = modules::RadioMode::Am});
	tester.gui.Frame();
	const std::vector<ImVec2> rows = FindRows(tester);
	const std::vector<ImVec2> filterKeys = FindKeys(tester, rows[1]);
	tester.gui.Click(filterKeys[1]);
	CHECK(!LooksOn(tester, filterKeys, 0));
	CHECK(LooksOn(tester, filterKeys, 1));
}

TEST(RadioPanelSetsTheFilterOfEachMode)
{
	RadioPanelTester tester;
	for (const modules::RadioMode mode : modules::kRadioModes)
	{
		tester.radio.SetSettings({.mode = mode});
		tester.gui.Frame();
		const std::vector<ImVec2> keys = FindKeys(tester, FindRows(tester)[1]);
		const std::span<const double> widths = modules::FilterWidths(mode);
		CHECK_EQUAL(keys.size(), widths.size());
		for (size_t i = 0; i < widths.size(); ++i)
		{
			tester.gui.Click(keys[i]);
			CHECK_EQUAL(tester.radio.GetBand().Width(), widths[i]);
		}
	}
	// SSB keeps the low tones out
	tester.radio.SetSettings({.mode = modules::RadioMode::Lsb});
	tester.gui.Frame();
	tester.gui.Click(FindKeys(tester, FindRows(tester)[1])[0]);
	CHECK_EQUAL(tester.radio.GetBand().lowEdge, -2'100.0);
	CHECK_EQUAL(tester.radio.GetBand().highEdge, -300.0);
}

TEST(RadioPanelSetsSquelchAndVolume)
{
	RadioPanelTester tester;
	tester.radio.SetSettings({.mode = modules::RadioMode::Am});
	tester.gui.Frame();
	const std::vector<ImVec2> rows = FindRows(tester);
	// From one end of the sliders to the other
	const auto ends = [](ImVec2 row)
	{
		return std::pair(ImVec2(modules::kPanelControlColumn + 6, row.y), ImVec2(ImGui::GetIO().DisplaySize.x - 12, row.y));
	};
	const auto [squelchOff, squelchHighest] = ends(rows[2]);
	tester.gui.Click(squelchHighest);
	CHECK(modules::CurrentModeSettings(tester.radio.Settings()).squelch == modules::kHighestSquelch);
	tester.gui.Click((squelchOff + squelchHighest) * 0.5f);
	CHECK_NEAR(*modules::CurrentModeSettings(tester.radio.Settings()).squelch, -65, 2);
	tester.gui.Click(squelchOff);
	CHECK(!modules::CurrentModeSettings(tester.radio.Settings()).squelch.has_value());

	const auto [left, right] = ends(rows[3]);
	tester.gui.Click(left);
	CHECK_EQUAL(tester.radio.Settings().volume, 0.0f);
	tester.gui.Click(right);
	CHECK_EQUAL(tester.radio.Settings().volume, 1.0f);
	tester.gui.Click((left + right) * 0.5f);
	CHECK_NEAR(tester.radio.Settings().volume, 0.5, 0.02);
}

// The station's name and radio text, under the meter
TEST(RadioPanelShowsWhatTheStationSendsByRds)
{
	test::TestStation station(98.5e6, test::TestStation::Program::Broadcast);
	RadioPanelTester tester;
	tester.radio.SetInput(&station.stream);
	tester.radio.SetCenter(test::TestStation::kFrequency, {});
	station.Begin();
	for (int i = 0; i < 250; ++i)
	{
		station.stream.Publish(station.NextBlock());
		while (tester.radio.Health().fill > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("RDS · TEST FM · Test 123"));
	FindRows(tester);
	station.End();
	for (int i = 0; i < 2000 && tester.radio.Status().rds.hasStationName; ++i)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		tester.gui.Frame();
	}
	CHECK(!tester.gui.ReadText().contains("RDS"));
}

TEST(RadioSettingsChangeDeEmphasisStereoAndRds)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	// Those of the mode, of the recording, then the label and the grid
	const std::vector<ImVec2> rows = tester.gui.FindControls({140, 0}, {140, 600});
	CHECK_EQUAL(rows.size(), 9u);
	const std::vector<ImVec2> keys = tester.gui.FindControls({modules::kSettingsControlColumn, rows[0].y}, {400, rows[0].y});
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

	tester.gui.Click(rows[1]);
	CHECK(!tester.radio.Settings().wfm.stereo);
	CHECK(tester.radio.Settings().wfm.rds);
	tester.gui.Click(rows[2]);
	CHECK(!tester.radio.Settings().wfm.rds);
	tester.gui.Click(rows[1]);
	CHECK(tester.radio.Settings().wfm.stereo);

	tester.radio.SetSettings({.wfm = {.deEmphasis = 75, .rds = false}, .label = "Kitchen", .volume = 0.2f});
	const float buttonX = ImGui::GetIO().DisplaySize.x - 20;
	const std::vector<ImVec2> buttons = tester.gui.FindControls({buttonX, 0}, {buttonX, 600});
	CHECK_EQUAL(buttons.size(), 6u);
	tester.gui.Click(buttons.back());
	// Only what belongs to the mode
	CHECK(tester.radio.Settings() == (modules::RadioSettings{.label = "Kitchen", .volume = 0.2f}));
}

TEST(RadioSettingsHaveTheOptionsOfTheMode)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	const auto rows = [&tester]
	{
		tester.gui.Frame();
		return tester.gui.FindControls({140, 0}, {140, 700});
	};

	tester.radio.SetSettings({.mode = modules::RadioMode::Nfm});
	std::vector<ImVec2> found = rows();
	CHECK_EQUAL(found.size(), 9u);
	tester.gui.Click(FindKeys(tester, found[0]).back());
	CHECK(!tester.radio.Settings().nfm.deEmphasis);
	// The list of tones, with off first
	const auto pickTone = [&tester, field = found[1]](size_t row)
	{
		tester.gui.Click(field);
		const std::vector<ImVec2> options = tester.gui.FindControls({140, field.y + 14}, {140, field.y + 110});
		tester.gui.Click(options.at(row));
		CHECK(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
	};
	pickTone(2);
	CHECK(tester.radio.Settings().nfm.toneSquelch == dsp::kCtcssTones[1]);
	pickTone(0);
	CHECK(!tester.radio.Settings().nfm.toneSquelch);
	tester.gui.Click(found[2]);
	CHECK(!tester.radio.Settings().nfm.cutSubAudio);

	tester.radio.SetSettings({.mode = modules::RadioMode::Am});
	found = rows();
	CHECK_EQUAL(found.size(), 12u);
	tester.gui.Click(FindKeys(tester, found[0]).front());
	CHECK(tester.radio.Settings().am.detector == modules::AmDetector::Envelope);
	tester.gui.Click(found[1]);
	CHECK(tester.radio.Settings().am.noiseBlanker);
	tester.gui.Click(found[2]);
	CHECK(tester.radio.Settings().am.autoNotch);

	tester.radio.SetSettings({.mode = modules::RadioMode::Cw});
	found = rows();
	CHECK_EQUAL(found.size(), 13u);
	const std::vector<ImVec2> pitches = FindKeys(tester, found[0]);
	CHECK_EQUAL(pitches.size(), modules::kCwPitches.size());
	tester.gui.Click(pitches[0]);
	CHECK_EQUAL(tester.radio.Settings().cw.pitch, modules::kCwPitches[0]);
	tester.gui.Click(found[1]);
	CHECK(!tester.radio.Settings().cw.peakFilter);
	tester.gui.Click(found[2]);
	CHECK(!tester.radio.Settings().cw.noiseBlanker);

	tester.radio.SetSettings({.mode = modules::RadioMode::Usb, .ssb = {.agc = {.isOn = false}}});
	found = rows();
	CHECK_EQUAL(found.size(), 11u);
	CHECK(tester.gui.ReadText().contains("USB / LSB"));
	tester.gui.Click(found[0]);
	CHECK(!tester.radio.Settings().ssb.noiseBlanker);
	tester.gui.Click(found[1]);
	CHECK(!tester.radio.Settings().ssb.autoNotch);
	const std::vector<ImVec2> reductions = FindKeys(tester, found[2]);
	CHECK_EQUAL(reductions.size(), 3u);
	tester.gui.Click(reductions[2]);
	CHECK(tester.radio.Settings().ssb.noiseReduction == modules::NoiseReduction::High);
	const float buttonX = ImGui::GetIO().DisplaySize.x - 20;
	tester.gui.Click(tester.gui.FindControls({buttonX, 0}, {buttonX, 700}).back());
	CHECK(tester.radio.Settings().ssb == modules::SsbSettings{});
	CHECK(tester.radio.Settings().mode == modules::RadioMode::Usb);
}

// FM sounds the same however strong the signal is, so its popover has no AGC. AM's carrier never pauses, so it has
// no hang.
TEST(RadioSettingsHaveAnAgcOnlyForAmplitudeModes)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	for (const modules::RadioMode mode : modules::kRadioModes)
	{
		tester.radio.SetSettings({.mode = mode});
		tester.gui.Frame();
		const std::string text = tester.gui.ReadText();
		const bool hasAgc = mode != modules::RadioMode::Wfm && mode != modules::RadioMode::Nfm;
		CHECK_EQUAL(text.contains("AGC"), hasAgc);
		CHECK_EQUAL(text.contains("Decay"), hasAgc);
		CHECK_EQUAL(text.contains("Hang"), hasAgc && mode != modules::RadioMode::Am);
	}
}

TEST(RadioSettingsSetTheAgc)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	tester.radio.SetSettings({.mode = modules::RadioMode::Usb});
	const auto rows = [&tester]
	{
		tester.gui.Frame();
		return tester.gui.FindControls({140, 0}, {140, 700});
	};
	const auto agc = [&tester] { return tester.radio.Settings().ssb.agc; };
	const auto ends = [](ImVec2 row)
	{
		return std::pair(
			ImVec2(modules::kSettingsControlColumn + 6, row.y), ImVec2(ImGui::GetIO().DisplaySize.x - 12, row.y));
	};
	// After the three rows of USB: Speed, Hang, Decay and Max gain
	std::vector<ImVec2> found = rows();
	CHECK_EQUAL(found.size(), 13u);
	std::vector<ImVec2> keys =
		tester.gui.FindControls({modules::kSettingsControlColumn, found[3].y}, {400, found[3].y});
	keys.resize(3);
	CHECK(LooksOn(tester, keys, 1));
	tester.gui.Click(keys[2]);
	CHECK(agc() == (modules::AgcSettings{.hang = 0.2, .decay = 0.2}));
	CHECK(LooksOn(tester, keys, 2));

	// A slider moved by hand leaves no key lit, and the keys leave the highest gain alone
	tester.gui.Click(ends(found[5]).second);
	CHECK_EQUAL(agc().decay, modules::kAgcDecays.back());
	for (size_t key = 0; key < 3; ++key)
		CHECK(!LooksOn(tester, keys, key));
	tester.gui.Click(ends(found[4]).first);
	CHECK_EQUAL(agc().hang, 0.0);
	tester.gui.Click(ends(found[6]).first);
	CHECK_EQUAL(agc().maxGain, modules::kLowestAgcMaxGain);
	tester.gui.Click(keys[1]);
	CHECK(agc() == (modules::AgcSettings{.hang = 0.5, .decay = 1, .maxGain = modules::kLowestAgcMaxGain}));

	// A key's tooltip tells what it sets
	tester.gui.MoveTo(keys[1]);
	for (int i = 0; i < 60; ++i)
		tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Hang 500 ms, decay 1 s"));

	// Off: a fixed gain in place of the other rows
	tester.gui.Click(keys[0]);
	CHECK(!agc().isOn);
	found = rows();
	CHECK_EQUAL(found.size(), 11u);
	CHECK(!tester.gui.ReadText().contains("Decay"));
	tester.gui.Click(ends(found[4]).second);
	CHECK_EQUAL(agc().fixedGain, modules::kHighestAgcGain);
	tester.gui.Click(ends(found[4]).first);
	CHECK_EQUAL(agc().fixedGain, 0.0f);

	// Reset brings back the mode's defaults, which in CW are Fast
	const float buttonX = ImGui::GetIO().DisplaySize.x - 20;
	tester.gui.Click(tester.gui.FindControls({buttonX, 0}, {buttonX, 700}).back());
	CHECK(agc() == modules::SsbSettings{}.agc);
	tester.radio.SetSettings({.mode = modules::RadioMode::Cw, .cw = {.agc = {.isOn = false}}});
	tester.gui.Frame();
	tester.gui.Click(tester.gui.FindControls({buttonX, 0}, {buttonX, 700}).back());
	found = rows();
	keys = tester.gui.FindControls({modules::kSettingsControlColumn, found[3].y}, {400, found[3].y});
	keys.resize(3);
	CHECK(LooksOn(tester, keys, 2));
}

TEST(RadioSettingsHaveTheLabelAndTheGridOfTheMode)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Radio 3"));
	const std::vector<ImVec2> rows = tester.gui.FindControls({140, 0}, {140, 600});
	CHECK_EQUAL(rows.size(), 9u);
	const ImVec2 label = rows[7];
	const ImVec2 grid = rows[8];
	tester.gui.Click(label);
	tester.gui.Type("Kitchen");
	CHECK_EQUAL(tester.radio.Settings().label, "Kitchen");
	tester.gui.Click({grid.x, grid.y + 100});
	CHECK_EQUAL(tester.radio.Label(), "Kitchen");

	CHECK_EQUAL(tester.radio.SnapStep(), 100e3);
	tester.gui.Click(grid);
	const std::vector<ImVec2> options = tester.gui.FindControls({140, grid.y + 14}, {140, grid.y + 400});
	CHECK(options.size() >= 4u);
	// The list is scrolled to show the current step, at its end
	tester.gui.Click(options[0]);
	const double picked = tester.radio.SnapStep();
	CHECK(picked < 100e3 && std::ranges::contains(modules::kSnapSteps, picked));
	// Each mode has its own
	modules::RadioSettings settings = tester.radio.Settings();
	settings.mode = modules::RadioMode::Nfm;
	tester.radio.SetSettings(settings);
	CHECK_EQUAL(tester.radio.SnapStep(), 12.5e3);
	CHECK_EQUAL(tester.radio.Settings().wfm.common.snapHz, picked);
}

TEST(RadioSnapsToTheChannelsOfTheAirBand)
{
	RadioPanelTester tester;
	modules::RadioSettings settings = tester.radio.Settings();
	settings.mode = modules::RadioMode::Am;
	settings.am.common.snapHz = 8'330;
	tester.radio.SetSettings(settings);
	// A third of 25 kHz, also after it was saved
	CHECK_EQUAL(tester.radio.SnapStep(), 25e3 / 3);
	const std::string state = tester.radio.SaveState();
	settings.am.common.snapHz = 5'000;
	tester.radio.SetSettings(settings);
	CHECK(tester.radio.LoadState(state, modules::StateUse::Session).has_value());
	CHECK_EQUAL(tester.radio.SnapStep(), 25e3 / 3);
}

TEST(RadioSettingsSetTheRecording)
{
	RadioPanelTester tester;
	tester.showsSettings = true;
	tester.radio.SetRecordingFolder("/somewhere");
	tester.gui.Frame();
	const std::vector<ImVec2> rows = tester.gui.FindControls({140, 0}, {140, 600});
	CHECK_EQUAL(rows.size(), 9u);
	const ImVec2 format = rows[3];
	const ImVec2 folder = rows[4];
	const ImVec2 name = rows[5];
	const ImVec2 whenOpen = rows[6];
	CHECK(tester.gui.ReadText().contains("{date} {time} {mode} {freq}"));
	// One format so far
	tester.gui.Click(format);
	const std::vector<ImVec2> formats = tester.gui.FindControls({140, format.y + 14}, {140, format.y + 60});
	CHECK_EQUAL(formats.size(), 1u);
	tester.gui.Click(formats.at(0));

	CHECK(tester.gui.ReadText().contains("at /somewhere"));
	tester.gui.Click(folder);
	tester.gui.Key(ImGuiKey_End);
	tester.gui.Type("/{year}-{month}");
	CHECK(tester.radio.RecordingFolder() == "/somewhere/{year}-{month}");
	// The default one stands there too, and comes back once the field is empty
	test::EmptyTextField(tester.gui);
	CHECK(tester.radio.Settings().recordingFolder.empty());
	CHECK(tester.radio.RecordingFolder() == tester.radio.DefaultRecordingFolder());
	tester.gui.Key(ImGuiKey_Enter);
	CHECK(tester.gui.ReadText().contains("at " + tester.radio.DefaultRecordingFolder().string()));

	CHECK(tester.host.askedForFolder == nullptr);
	const std::vector<ImVec2> controls = tester.gui.FindControls(folder, {999, folder.y});
	CHECK_EQUAL(controls.size(), 2u);
	tester.gui.Click(controls.back());
	CHECK(tester.host.askedForFolder == &tester.radio);

	tester.gui.Click(folder);
	tester.gui.Type("/iq/{mode}");
	tester.gui.Key(ImGuiKey_Enter);
	test::CheckMacroTooltips(tester.gui, tester.radio, folder, name, tester.radio.Settings().recordingName);
	tester.gui.Click(folder);
	test::EmptyTextField(tester.gui);
	tester.gui.Click(name);
	tester.gui.Key(ImGuiKey_End);
	tester.gui.Type("_x");
	CHECK_EQUAL(tester.radio.Settings().recordingName, "{date} {time} {mode} {freq}_x");
	tester.gui.Click(whenOpen);
	CHECK(!tester.radio.Settings().recordOnlyWhenOpen);

	// A bookmark leaves them alone
	const std::string state = tester.radio.SaveState();
	tester.radio.SetRecordingFolder("/elsewhere");
	tester.gui.Click(whenOpen);
	CHECK(tester.radio.LoadState(state, modules::StateUse::Bookmark));
	CHECK(tester.radio.RecordingFolder() == "/elsewhere");
	CHECK(tester.radio.Settings().recordOnlyWhenOpen);
	CHECK(tester.radio.LoadState(state, modules::StateUse::Session));
	CHECK(tester.radio.Settings().recordingFolder.empty());
	CHECK(!tester.radio.Settings().recordOnlyWhenOpen);
	CHECK_EQUAL(tester.radio.Settings().recordingName, "{date} {time} {mode} {freq}_x");
}
