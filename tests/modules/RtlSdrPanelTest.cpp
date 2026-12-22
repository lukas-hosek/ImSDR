// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrPanel.hpp"
#include "support/FakeRtlSdr.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/UpdateUntil.hpp"

#include <imgui_bevel/Form.hpp>

using namespace std::chrono_literals;
using modules::RtlSdrSettings;
using modules::SourceState;

static const std::string kRtlSdrPanelSerial = "00000001";

// Draws either the window's content or that of the cog's popover
struct RtlSdrPanelTester
{
	// In the order from the top
	enum BodyControl
	{
		kGain,
		kBiasTee,
		kCorrections,
		kRate,
		kDecimation,
		kFilter,
		kBodyControlCount
	};

	// Of the sliders' tracks
	static constexpr float kLeftEnd = modules::kPanelControlColumn + 10;
	static constexpr float kRightEnd = 336;

	const RtlSdrSettings& Settings() const { return source.Settings(); }

	// They go through the first key of a row
	std::vector<ImVec2> ControlsFromTheTop() { return gui.FindControls({kLeftEnd + 10, 0}, {kLeftEnd + 10, 400}); }
	std::vector<ImVec2> KeysOf(BodyControl row)
	{
		const float y = ControlsFromTheTop().at(row).y;
		return gui.FindControls({modules::kPanelControlColumn, y}, {400, y});
	}
	bool HasText(const char* text) { return gui.ReadText().contains(text); }

	// Only then is it known which tuner it has
	void Start()
	{
		source.Start();
		CHECK(test::UpdateUntil(source, [this] { return source.GetStatus().state == SourceState::Running; }));
	}

	test::RtlSdrDesk desk{{kRtlSdrPanelSerial}};
	modules::RtlSdrControl control{std::make_unique<test::FakeRtlSdrLibrary>(desk), 20ms};
	modules::RtlSdrSource source{control, kRtlSdrPanelSerial};
	modules::RtlSdrPanel panel{source};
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

TEST(RtlSdrPanelSetsTheGain)
{
	RtlSdrPanelTester tester;
	tester.source.Tune(100e6, {});
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	CHECK_EQUAL(controls.size(), static_cast<size_t>(RtlSdrPanelTester::kBodyControlCount));
	CHECK(tester.HasText("20.7 dB"));
	CHECK_EQUAL(tester.panel.Summary(), "Gain 20.7 dB · 2.4 MS/s");

	const float y = controls[RtlSdrPanelTester::kGain].y;
	RtlSdrSettings expected = tester.Settings();
	tester.gui.Click({RtlSdrPanelTester::kRightEnd, y});
	expected.gain = 496;
	CHECK(tester.Settings() == expected);
	CHECK(tester.HasText("49.6 dB"));
	tester.gui.Click({RtlSdrPanelTester::kLeftEnd, y});
	expected.gain = 0;
	CHECK(tester.Settings() == expected);
	CHECK_EQUAL(tester.panel.Summary(), "Gain 0.0 dB · 2.4 MS/s");

	// All the way, it stops at each of the tuner's steps
	std::vector<int> gains;
	tester.gui.MoveTo({RtlSdrPanelTester::kLeftEnd, y});
	tester.gui.Press();
	for (float x = RtlSdrPanelTester::kLeftEnd; x <= RtlSdrPanelTester::kRightEnd; ++x)
	{
		tester.gui.MoveTo({x, y});
		if (gains.empty() || gains.back() != tester.Settings().gain)
			gains.push_back(tester.Settings().gain);
	}
	tester.gui.Release();
	CHECK(std::ranges::equal(gains, modules::kRtlSdrGains));
}

TEST(RtlSdrPanelSwitchesTheBiasTee)
{
	RtlSdrPanelTester tester;
	const std::vector<ImVec2> keys = tester.KeysOf(RtlSdrPanelTester::kBiasTee);
	CHECK_EQUAL(keys.size(), 1u);
	RtlSdrSettings expected = tester.Settings();
	CHECK(!expected.biasTee);
	for (const bool isOn : {true, false})
	{
		tester.gui.Click(keys[0]);
		expected.biasTee = isOn;
		CHECK(tester.Settings() == expected);
	}
	CHECK(tester.HasText("Puts 4.5 V on the antenna port"));
}

TEST(RtlSdrPanelHasNoIqBalancer)
{
	RtlSdrPanelTester tester;
	const std::vector<ImVec2> keys = tester.KeysOf(RtlSdrPanelTester::kCorrections);
	CHECK_EQUAL(keys.size(), 1u);
	RtlSdrSettings expected = tester.Settings();
	CHECK(expected.dcBlock);
	for (const bool isOn : {false, true})
	{
		tester.gui.Click(keys[0]);
		expected.dcBlock = isOn;
		CHECK(tester.Settings() == expected);
	}
	CHECK(tester.HasText("Removes the DC spike"));
}

TEST(RtlSdrPanelStopsAtEveryRate)
{
	RtlSdrPanelTester tester;
	const float y = tester.ControlsFromTheTop().at(RtlSdrPanelTester::kRate).y;
	CHECK(tester.HasText("2.4 MS/s"));
	std::vector<double> rates;
	tester.gui.MoveTo({RtlSdrPanelTester::kLeftEnd, y});
	tester.gui.Press();
	for (float x = RtlSdrPanelTester::kLeftEnd; x <= RtlSdrPanelTester::kRightEnd; ++x)
	{
		tester.gui.MoveTo({x, y});
		if (rates.empty() || rates.back() != tester.Settings().sampleRate)
			rates.push_back(tester.Settings().sampleRate);
	}
	tester.gui.Release();
	CHECK(std::ranges::equal(rates, modules::kRtlSdrSampleRates));
	CHECK(tester.HasText("3.2 MS/s"));
	CHECK(tester.HasText("Span 3.2 MHz, no decimation"));
	tester.gui.Click({RtlSdrPanelTester::kLeftEnd, y});
	CHECK(tester.HasText("0.96 MS/s"));
	CHECK(tester.HasText("Span 960 kHz, no decimation"));
}

TEST(RtlSdrPanelSetsTheDecimationAndTheFilter)
{
	RtlSdrPanelTester tester;
	tester.source.Tune(100e6, {});
	RtlSdrSettings expected = tester.Settings();
	const std::vector<ImVec2> decimations = tester.KeysOf(RtlSdrPanelTester::kDecimation);
	CHECK_EQUAL(decimations.size(), 5u);
	for (size_t index = 0; index < decimations.size(); ++index)
	{
		tester.gui.Click(decimations[index]);
		expected.decimation = 1 << index;
		CHECK(tester.Settings() == expected);
	}
	CHECK(tester.HasText("Span 150 kHz · 150 kS/s to the DSP"));

	const std::vector<ImVec2> filters = tester.KeysOf(RtlSdrPanelTester::kFilter);
	CHECK_EQUAL(filters.size(), 3u);
	CHECK_EQUAL(expected.filterWidth, 2.8e6);
	tester.gui.Click(filters[0]);
	expected.filterWidth = 2.1e6;
	CHECK(tester.Settings() == expected);
	CHECK(tester.HasText("only 1.8 MHz of it stay usable"));
	tester.gui.Click(filters[1]);
	expected.filterWidth = 2.8e6;
	CHECK(tester.Settings() == expected);
	CHECK(tester.HasText("The whole usable span"));
	tester.gui.Click(filters[2]);
	expected.filterWidth = 6e6;
	CHECK(tester.Settings() == expected);
	CHECK(tester.HasText("lets in more from outside"));
}

TEST(RtlSdrPanelTellsWhatIsDifferentOnHf)
{
	RtlSdrPanelTester tester;
	tester.source.Tune(100e6, {});
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	const std::vector<ImVec2> filters = tester.KeysOf(RtlSdrPanelTester::kFilter);

	struct Place
	{
		double frequency;
		bool isHf;
		bool isMirrored;
	};
	constexpr Place kPlaces[] = {{100e6, false, false}, {26.5e6, false, false}, {26.4e6, true, true},
		{14.5e6, true, true}, {14.4e6, true, false}, {1.2e6, true, false}, {30e6, false, false}};
	for (const auto& [frequency, isHf, isMirrored] : kPlaces)
	{
		tester.source.Tune(frequency, {});
		tester.gui.Frame();
		CHECK_EQUAL(tester.HasText("auto"), isHf);
		CHECK_EQUAL(tester.HasText("20.7 dB"), !isHf);
		CHECK_EQUAL(tester.HasText("HF without the tuner: the gain is automatic"), isHf && !isMirrored);
		CHECK_EQUAL(
			tester.HasText("HF without the tuner: 2.3 to 14.4 MHz is mirrored into this range"), isMirrored);
		CHECK_EQUAL(tester.panel.Summary(), isHf ? "HF · 2.4 MS/s" : "Gain 20.7 dB · 2.4 MS/s");
		CHECK_EQUAL(tester.gui.CanUse(controls[RtlSdrPanelTester::kGain]), !isHf);
		for (const ImVec2 filter : filters)
			CHECK_EQUAL(tester.gui.CanUse(filter), !isHf);
		for (const int control : {RtlSdrPanelTester::kBiasTee, RtlSdrPanelTester::kCorrections,
				 RtlSdrPanelTester::kRate, RtlSdrPanelTester::kDecimation})
			CHECK(tester.gui.CanUse(controls[static_cast<size_t>(control)]));
	}
}

TEST(RtlSdrPanelShowsTheMirroredRangeAsRf)
{
	RtlSdrPanelTester tester;
	tester.source.Tune(20e6, {dsp::Converter::Mixing::SdrPlusLo, 100e6});
	CHECK(tester.HasText("102.3 to 114.4 MHz is mirrored"));
	tester.source.Tune(20e6, {dsp::Converter::Mixing::LoMinusSdr, 100e6});
	CHECK(tester.HasText("85.6 to 97.7 MHz is mirrored"));
}

TEST(RtlSdrPanelHasNothingSpecialOnHfWithAnUpconverter)
{
	RtlSdrPanelTester tester;
	tester.desk.chip = "R828D";
	tester.desk.manufacturer = "RTLSDRBlog";
	tester.desk.product = "Blog V4";
	tester.source.Tune(20e6, {});
	tester.Start();
	CHECK(tester.HasText("20.7 dB"));
	CHECK(!tester.HasText("HF without the tuner"));
	CHECK_EQUAL(tester.panel.Summary(), "Gain 20.7 dB · 2.4 MS/s");
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	CHECK(tester.gui.CanUse(controls.at(RtlSdrPanelTester::kGain)));
	CHECK(tester.gui.CanUse(controls.at(RtlSdrPanelTester::kFilter)));
	tester.isSettings = true;
	CHECK(tester.HasText("R828D tuner"));
}

TEST(RtlSdrPanelHasAllControlsInTheNarrowestSidebar)
{
	RtlSdrPanelTester tester;
	// What is left beside the scroll bar
	tester.width = modules::kPanelControlColumn + 182;
	tester.source.Tune(100e6, {});
	tester.gui.Frame();
	const std::pair<RtlSdrPanelTester::BodyControl, size_t> rows[] = {{RtlSdrPanelTester::kGain, 1},
		{RtlSdrPanelTester::kBiasTee, 1}, {RtlSdrPanelTester::kCorrections, 1}, {RtlSdrPanelTester::kRate, 1},
		{RtlSdrPanelTester::kDecimation, 5}, {RtlSdrPanelTester::kFilter, 3}};
	for (const auto& [row, count] : rows)
	{
		const std::vector<ImVec2> keys = tester.KeysOf(row);
		CHECK_EQUAL(keys.size(), count);
		CHECK(keys.back().x < tester.width);
	}
	tester.gui.Click(tester.KeysOf(RtlSdrPanelTester::kDecimation).back());
	CHECK_EQUAL(tester.Settings().decimation, 16);
}

TEST(RtlSdrPanelHasTheSettingsOfTheDevice)
{
	RtlSdrPanelTester tester;
	tester.isSettings = true;
	CHECK(tester.HasText("00000001"));
	CHECK(!tester.HasText("tuner"));
	tester.source.Tune(100e6, {});
	tester.Start();
	CHECK(tester.HasText("R820T tuner"));

	const std::vector<ImVec2> fields = tester.gui.FindControls({140, 0}, {140, 400});
	CHECK_EQUAL(fields.size(), 1u); // the PPM
	RtlSdrSettings expected = tester.Settings();
	tester.gui.Click(fields[0]);
	tester.gui.Type("-12.5");
	expected.ppm = -12.5;
	CHECK(tester.Settings() == expected);

	tester.source.SetSettings({.gain = 0, .biasTee = true, .dcBlock = false, .sampleRate = 1.2e6,
		.filterWidth = 2.1e6, .decimation = 4, .ppm = 5});
	// The PPM field is as wide as the panel, so it is the first one there
	const std::vector<ImVec2> buttons = tester.gui.FindControls({310, 0}, {310, 400});
	CHECK_EQUAL(buttons.size(), 2u);
	tester.gui.Click(buttons.back());
	CHECK(tester.Settings() == RtlSdrSettings());
	CHECK(tester.HasText("All settings of this RTL-SDR back to their defaults"));
}

TEST(RtlSdrPanelGreysOutWhatIsLocked)
{
	RtlSdrPanelTester tester;
	tester.source.Tune(100e6, {});
	const std::vector<ImVec2> controls = tester.ControlsFromTheTop();
	tester.isSettings = true;
	tester.gui.Frame();
	const std::vector<ImVec2> fields = tester.gui.FindControls({310, 0}, {310, 400});
	CHECK_EQUAL(fields.size(), 2u); // the PPM and Reset
	for (const bool isLocked : {false, true})
	{
		tester.source.SetLock(isLocked ? "Baseband" : "");
		tester.isSettings = false;
		for (const int control :
			{RtlSdrPanelTester::kRate, RtlSdrPanelTester::kDecimation, RtlSdrPanelTester::kFilter})
			CHECK_EQUAL(tester.gui.CanUse(controls.at(static_cast<size_t>(control))), !isLocked);
		for (const int control :
			{RtlSdrPanelTester::kGain, RtlSdrPanelTester::kBiasTee, RtlSdrPanelTester::kCorrections})
			CHECK(tester.gui.CanUse(controls.at(static_cast<size_t>(control))));
		CHECK_EQUAL(tester.HasText("Locked while Baseband records"), isLocked);
		tester.isSettings = true;
		for (const ImVec2 field : fields)
			CHECK_EQUAL(tester.gui.CanUse(field), !isLocked);
	}
}
