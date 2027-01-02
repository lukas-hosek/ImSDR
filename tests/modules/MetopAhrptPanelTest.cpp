// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BlockPool.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptPanel.hpp"
#include "support/AhrptSignal.hpp"
#include "support/FakePanelHost.hpp"
#include "support/ImGuiTester.hpp"
#include "support/RecordingRowsTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <imgui_bevel/Style.hpp>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

using modules::MetopAhrptDecoder;
using modules::MetopAhrptReadings;
using modules::MetopAhrptStatus;
using RecordingState = modules::RecordingStatus::State;

// The display with a status that the test writes, in a window that is as wide as on the design
struct AhrptDisplayTester
{
	void Show(RecordingState newRecording = RecordingState::Off)
	{
		recording = newRecording;
		gui.Frame();
	}

	static MetopAhrptReadings Signal(float snr, int wrongBits, float correctedBytes)
	{
		return {.hasSignal = true, .snr = snr, .receivedBits = 5'000'000, .wrongBits = wrongBits,
			.correctedBytes = correctedBytes};
	}

	// Where the display has something in this colour, between two heights
	static ImRect Extent(ImU32 color, float top, float bottom)
	{
		return test::ImGuiTester::Extent(color, ImRect(kLeft, top, kLeft + kWidth, bottom));
	}

	static constexpr float kLeft = 11;
	static constexpr float kTop = 10;
	static constexpr float kWidth = 308;
	// From the design, below the top
	static constexpr float kHistoryTop = kTop + 36 + 6;
	static constexpr float kConstellationTop = kHistoryTop + 96 + 6;
	static constexpr float kErrorsTop = kConstellationTop + kWidth + 6;

	MetopAhrptStatus status = {.isRunning = true};
	RecordingState recording = RecordingState::Off;
	test::FakePanelHost host;
	modules::MetopAhrptDisplay display{host.CreateConstellationView()};
	test::FakeConstellationView& constellation = *host.constellation;
	float bottom = 0;
	test::ImGuiTester gui{[this]
	{
		// The rows of a form measure from the edge of the window
		ImGui::SetCursorPos({0, kTop});
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kLeft, 0));
		ImGui::BeginChild("body", ImVec2(kWidth + 2 * kLeft, 600), ImGuiChildFlags_AlwaysUseWindowPadding);
		ImGui::PopStyleVar();
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
		display.Render(status, recording);
		bottom = ImGui::GetCursorScreenPos().y;
		ImGui::PopStyleVar();
		ImGui::EndChild();
	}};
};

TEST(AhrptWindowHasDashesWithoutASignal)
{
	AhrptDisplayTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	tester.Show();
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("BER") && text.contains("Reed-Sol."));
	CHECK(!text.contains("/ 16") && !text.contains("e-"));
	CHECK(text.contains("not recording"));
	// The rows of the errors are faded, and nothing is lit
	CHECK(tester.Extent(colors.text, tester.kErrorsTop, tester.kErrorsTop + 50).GetWidth() < 0);
	CHECK(tester.Extent(colors.accent, tester.kErrorsTop, tester.kErrorsTop + 50).GetWidth() < 0);
	CHECK(tester.Extent(colors.warn, 0, 700).GetWidth() < 0);
	CHECK_NEAR(tester.bottom, tester.kErrorsTop + 2 * 28 + 20, 8);

	tester.Show(RecordingState::Armed);
	CHECK(tester.gui.ReadText().contains("no frames yet"));
}

TEST(AhrptWindowShowsHowGoodTheSignalIs)
{
	AhrptDisplayTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	struct Case
	{
		MetopAhrptReadings readings;
		std::vector<const char*> texts;
		float snrLevel;
		bool isTooWeak;
	};
	const std::vector<Case> cases = {
		{AhrptDisplayTester::Signal(16.6f, 3, 0), {"16.6", "6.0e-7", "0.0 / 16"}, 0.83f, false},
		{AhrptDisplayTester::Signal(5.2f, 175'000, 1.5f), {"5.2", "3.5e-2", "1.5 / 16"}, 0.26f, false},
		{AhrptDisplayTester::Signal(4.3f, 255'000, 14.9f), {"4.3", "5.1e-2", "14.9 / 16"}, 0.215f, true},
		// Not one wrong bit in all that came
		{AhrptDisplayTester::Signal(18, 0, 0), {"18.0", "< 2e-7", "0.0 / 16"}, 0.9f, false},
		// Before the first frames, there is only the SNR
		{{.hasSignal = true, .snr = 12.3f}, {"12.3"}, 0.615f, false},
		{AhrptDisplayTester::Signal(25, 0, 0), {"25.0"}, 1, false},
		{AhrptDisplayTester::Signal(-1.2f, 400'000, 16), {"-1.2", "8.0e-2", "16.0 / 16"}, 0, true},
	};
	for (const Case& expected : cases)
	{
		tester.status.readings = expected.readings;
		tester.Show();
		const std::string text = tester.gui.ReadText();
		for (const char* const part : expected.texts)
			CHECK(text.contains(part));
		CHECK_EQUAL(text.contains("/ 16"), expected.readings.receivedBits > 0);
		// The meter begins right of the number, and ends at the edge
		const ImRect fill = test::ImGuiTester::Extent(expected.isTooWeak ? colors.warn : colors.grabHighlight,
			ImRect(tester.kLeft + 128, tester.kTop, tester.kLeft + tester.kWidth, tester.kTop + 36),
			test::ImGuiTester::kGradientColor);
		const float width = AhrptDisplayTester::kWidth - 128 - 2;
		const float right = tester.kLeft + 129;
		CHECK_NEAR(fill.Max.x > 0 ? (fill.Max.x - right) / width : 0, expected.snrLevel, 0.01);
		// Everything warns, or nothing
		for (const float top : {tester.kTop, tester.kErrorsTop, tester.kErrorsTop + 28})
			CHECK_EQUAL(tester.Extent(colors.warn, top, top + 22).GetWidth() > 0, expected.isTooWeak);
	}
}

// Decades of the BER, and what is left of what Reed-Solomon can correct
TEST(AhrptWindowErrorBarsAreFullWithoutErrors)
{
	AhrptDisplayTester tester;
	const auto levelOf = [&tester](int row)
	{
		const float top = tester.kErrorsTop + 28 * static_cast<float>(row);
		const ImRect fill = test::ImGuiTester::Extent(bevel::GetStyle().colors.grabHighlight,
			ImRect(tester.kLeft + 100, top, tester.kLeft + tester.kWidth - 82, top + 22),
			test::ImGuiTester::kGradientColor);
		return fill.Max.x > 0 ? (fill.Max.x - tester.kLeft - 101) / (AhrptDisplayTester::kWidth - 100 - 82 - 2) : 0;
	};
	struct Case
	{
		int wrongBits;
		float correctedBytes;
		float level;
		float byteLevel;
	};
	for (const Case& expected : {Case{5'000, 0, 1.0f / 3, 1}, Case{50, 4, 2.0f / 3, 0.75f}, Case{0, 12, 0.95f, 0.25f},
			Case{2'000'000, 16, 0, 0}})
	{
		tester.status.readings = AhrptDisplayTester::Signal(10, expected.wrongBits, expected.correctedBytes);
		tester.Show();
		CHECK_NEAR(levelOf(0), expected.level, 0.01);
		CHECK_NEAR(levelOf(1), expected.byteLevel, 0.01);
	}
}

TEST(AhrptWindowCountsTheFramesOfTheRecording)
{
	AhrptDisplayTester tester;
	tester.status.receivedFrames = 115'800;
	tester.status.lostFrames = 9;
	tester.Show(RecordingState::Recording);
	CHECK(tester.gui.ReadText().contains("115 800 received, 9 lost"));
	// It stays until the next one
	tester.Show(RecordingState::Off);
	CHECK(tester.gui.ReadText().contains("115 800 received, 9 lost"));
	tester.Show(RecordingState::Armed);
	CHECK(tester.gui.ReadText().contains("no frames yet"));
	tester.status.receivedFrames = 999;
	tester.status.lostFrames = 1'234'567;
	tester.Show(RecordingState::Recording);
	CHECK(tester.gui.ReadText().contains("999 received, 1 234 567 lost"));
}

TEST(AhrptWindowDrawsTheLastFifteenMinutes)
{
	AhrptDisplayTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	MetopAhrptReadings& readings = tester.status.readings;
	const auto extent = [&](ImU32 color)
	{
		return tester.Extent(color, tester.kHistoryTop, tester.kHistoryTop + 96);
	};
	const auto line = [&] { return extent(colors.accentTextHover); };
	const auto bars = [&] { return extent(colors.warn); };
	tester.Show();
	CHECK(line().GetWidth() < 0);

	// Five minutes, a third of the graph. 20 dB is at the top.
	readings.seconds = 300;
	for (size_t second = 0; second < readings.seconds; ++second)
		readings.history[second] = {.hasSignal = true, .snr = second < 150 ? 20.0f : 10.0f, .received = 1};
	tester.Show();
	CHECK_NEAR(line().Min.x, tester.kLeft + 1, 2);
	CHECK_NEAR(line().GetWidth(), 299.0 / 900 * 306, 3);
	CHECK_NEAR(line().Min.y, tester.kHistoryTop + 4, 2);
	CHECK_NEAR(line().Max.y, tester.kHistoryTop + 48, 2);
	CHECK(bars().GetWidth() < 0);

	// Lost frames stand at the bottom, and only where they were lost
	readings.history[100].lost = 1;
	tester.Show();
	CHECK_NEAR(bars().GetCenter().x, tester.kLeft + 1 + 100.0 / 900 * 306, 2);
	CHECK_NEAR(bars().GetWidth(), 3, 1.5);
	CHECK_NEAR(bars().Max.y, tester.kHistoryTop + 95, 1);
	const float full = bars().GetHeight();
	readings.history[100].lost = 0.1f;
	tester.Show();
	CHECK(bars().GetHeight() < full / 2 && bars().GetHeight() >= 3);
	readings.history[100].lost = 0;

	// The signal was away for a while: no line across the gap
	for (size_t second = 100; second < 200; ++second)
		readings.history[second] = {};
	tester.Show();
	const float gapLeft = tester.kLeft + 1 + 102.0f / 900 * 306;
	const float gapRight = tester.kLeft + 1 + 198.0f / 900 * 306;
	CHECK(test::ImGuiTester::Extent(colors.accentTextHover,
		ImRect(gapLeft, tester.kHistoryTop, gapRight, tester.kHistoryTop + 96)).GetWidth() < 0);
	CHECK_NEAR(line().GetWidth(), 299.0 / 900 * 306, 3);

	// Full, it reaches from one edge to the other
	readings.seconds = readings.history.size();
	readings.history.fill({.hasSignal = true, .snr = 15, .received = 1});
	tester.Show();
	CHECK_NEAR(line().GetWidth(), 306, 3);
}

TEST(AhrptWindowPassesEachWindowOfSymbolsOnce)
{
	AhrptDisplayTester tester;
	MetopAhrptReadings& readings = tester.status.readings;
	const auto receive = [&readings](uint32_t count)
	{
		for (; count > 0; --count)
		{
			readings.symbols[readings.batchCount % MetopAhrptReadings::kBatches].fill(
				std::complex(static_cast<int16_t>(readings.batchCount), int16_t{0}));
			++readings.batchCount;
		}
	};
	const auto shown = [&tester]
	{
		std::vector<int> numbers;
		for (const std::vector<std::complex<int16_t>>& batch : tester.constellation.batches)
		{
			CHECK_EQUAL(batch.size(), size_t{MetopAhrptDecoder::kSymbolCount});
			numbers.push_back(batch.front().real());
		}
		return numbers;
	};
	tester.Show();
	CHECK(tester.constellation.batches.empty());
	receive(1);
	tester.Show();
	tester.Show();
	CHECK(shown() == std::vector{0});
	receive(2);
	tester.Show();
	CHECK(shown() == (std::vector{0, 1, 2}));
	// After a slow frame, the older ones are gone
	receive(7);
	tester.Show();
	CHECK(shown() == (std::vector{0, 1, 2, 6, 7, 8, 9}));
	// A square inside the edges of its well, with the ideal symbols half way to them
	CHECK_NEAR(tester.constellation.drawnAt.x, tester.kLeft + 1, 0.01);
	CHECK_NEAR(tester.constellation.drawnAt.y, tester.kConstellationTop + 1, 0.01);
	CHECK_NEAR(tester.constellation.drawnSize, AhrptDisplayTester::kWidth - 2, 0.01);
	CHECK_NEAR(tester.constellation.drawnReach, 2.0 * MetopAhrptDecoder::kSymbolLevel, 0.01);

	// The next run begins at 0 again, and what a stopped one left is taken away
	readings.batchCount = 0;
	receive(2);
	tester.Show();
	CHECK(shown() == (std::vector{0, 1}));
	tester.status.isRunning = false;
	tester.Show();
	CHECK(tester.constellation.batches.empty());
	tester.status.isRunning = true;
	tester.Show();
	CHECK(shown() == (std::vector{0, 1}));
}

struct AhrptPanelTester
{
	explicit AhrptPanelTester(int number = 1) : module(app.context, number) {}

	test::TestContext app;
	modules::MetopAhrptModule module;
	test::FakePanelHost host;
	modules::MetopAhrptPanel panel{module, host};
	bool showsSettings = true;
	test::ImGuiTester gui{[this]
	{
		module.Update();
		if (showsSettings)
			panel.DrawSettings();
		else
			panel.DrawBody();
	}};
};

TEST(AhrptPanelHasANumberOnlyBesideOthers)
{
	const AhrptPanelTester first;
	CHECK_EQUAL(first.panel.Title(), "MetOp AHRPT");
	CHECK(!first.panel.HasNumber());
	CHECK(first.panel.HasSettings());
}

TEST(AhrptPanelNumbersTheSecondDecoder)
{
	const AhrptPanelTester second(2);
	CHECK_EQUAL(second.panel.Title(), "MetOp AHRPT 2");
	CHECK(second.panel.HasNumber());
}

TEST(AhrptPanelDescribesItsRecordingInFewLetters)
{
	const AhrptPanelTester tester;
	CHECK_EQUAL(tester.panel.DescribeRecording({.state = RecordingState::Armed}), "armed");
	CHECK_EQUAL(tester.panel.DescribeRecording(
		{.state = RecordingState::Recording, .seconds = 83.8, .bytes = 36'676'608}), "01:23 · 37 MB");
	CHECK_EQUAL(tester.panel.DescribeRecording(
		{.state = RecordingState::Finishing, .seconds = 851, .bytes = 350'704'640}), "14:11 · 351 MB");
}

TEST(AhrptPanelSetsTheRecordingAndTheDecoder)
{
	AhrptPanelTester tester;
	const std::string text = tester.gui.ReadText();
	for (const char* const part : {"RECORDING", "Format", "CADU", "Folder", "Name", "DECODER", "Label", "Snap to"})
		CHECK(text.contains(part));

	// Folder, name, label and snap. The format can't be chosen.
	const std::vector<ImVec2> rows = tester.gui.FindControls({250, 40}, {250, 300});
	CHECK_EQUAL(rows.size(), 4u);
	if (rows.size() < 4)
		return;
	const auto type = [&tester](ImVec2 row, const char* newText)
	{
		tester.gui.Click(row);
		tester.gui.Type(newText);
		tester.gui.Key(ImGuiKey_Enter);
	};
	type(rows[2], "Metop-C");
	CHECK_EQUAL(tester.module.Settings().label, "Metop-C");
	CHECK_EQUAL(tester.module.Label(), "Metop-C");
	// The window keeps its name
	CHECK_EQUAL(tester.panel.Title(), "MetOp AHRPT");
	tester.gui.Click(rows[0]);
	test::EmptyTextField(tester.gui);
	CHECK(tester.module.Settings().recordingFolder.empty());
	tester.gui.Type("/passes/{year}/{label}");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK(tester.module.RecordingFolder() == "/passes/{year}/{label}");
	const std::vector<ImVec2> controls = tester.gui.FindControls(rows[0], {999, rows[0].y});
	CHECK_EQUAL(controls.size(), 2u);
	tester.gui.Click(controls.back());
	CHECK(tester.host.askedForFolder == &tester.module);
	test::CheckMacroTooltips(tester.gui, tester.module, rows[0], rows[1], tester.module.Settings().recordingName);
	type(rows[1], "{label} {date}");
	CHECK(tester.module.Settings().recordingName.contains("{label} {date}"));

	const double before = tester.module.Settings().snapHz;
	tester.gui.Click(rows[3]);
	const std::vector<ImVec2> steps = tester.gui.FindControls({250, rows[3].y + 14}, {250, rows[3].y + 200});
	CHECK(steps.size() > 2);
	if (steps.empty())
		return;
	tester.gui.Click(steps.front());
	CHECK(tester.module.Settings().snapHz != before);
	CHECK_EQUAL(tester.module.SnapStep(), tester.module.Settings().snapHz);
}

// A module with a source, for what the header says
struct AhrptHeaderTester : AhrptPanelTester
{
	~AhrptHeaderTester() { module.SetInput(nullptr); }

	static constexpr double kFrequency = 1'701.3e6;
	static constexpr int kBlockSamples = 50'000;

	void Begin(double sampleRate)
	{
		module.SetInput(&stream);
		module.SetCenter(kFrequency, {});
		stream.BeginRun({.sampleRate = sampleRate, .maxBlockSamples = kBlockSamples}, pool);
	}

	void Publish(std::span<const std::complex<float>> samples)
	{
		base::Ref<dsp::Block> block;
		CHECK(test::UpdateUntil(module, [&] { return static_cast<bool>(block = pool.TryAcquire()); }));
		if (!block)
			return;
		block->Prepare({.firstSample = place, .centerFrequency = kFrequency}, dsp::SampleFormat::Cf32,
			static_cast<int>(samples.size()));
		std::ranges::copy(samples, block->WritableSamples().begin());
		place += samples.size();
		stream.Publish(block);
	}

	// The status comes with the blocks
	bool PublishUntil(auto&& isTrue)
	{
		return test::UpdateUntil(module, [&]
		{
			Publish({});
			return isTrue();
		});
	}

	void End()
	{
		stream.AnnounceEnd();
		stream.EndRun(dsp::RunEnd::Stopped);
		stream.ReleaseRun();
		CHECK(test::UpdateUntil(module, [this] { return !module.Status().isRunning; }));
	}

	dsp::BlockPool pool{kBlockSamples * sizeof(std::complex<float>)};
	const dsp::BlockPool::Reservation reservation = pool.Reserve(4);
	dsp::BlockStream stream;
	uint64_t place = 0;
};

TEST(AhrptPanelTellsWhetherItReceives)
{
	AhrptHeaderTester tester;
	CHECK_EQUAL(tester.panel.Summary(), "");
	tester.Begin(5e6);
	CHECK(tester.PublishUntil([&] { return tester.panel.Summary() == "searching"; }));
	CHECK_EQUAL(tester.panel.Warning(), "");
	CHECK_EQUAL(tester.panel.DescribeRecording({.state = RecordingState::Armed}), "waiting");

	const std::vector<std::complex<float>> samples = test::AhrptSignal(80).Samples(5e6, 9);
	for (std::span<const std::complex<float>> rest = samples; !rest.empty();)
	{
		const size_t count = std::min<size_t>(rest.size(), AhrptHeaderTester::kBlockSamples);
		tester.Publish(rest.first(count));
		rest = rest.subspan(count);
	}
	CHECK(tester.PublishUntil([&] { return tester.panel.Summary() != "searching"; }));
	CHECK(tester.panel.Summary().ends_with(" dB"));
	CHECK_NEAR(std::stof(tester.panel.Summary()), 9, 0.5);
	tester.End();
	CHECK_EQUAL(tester.panel.Summary(), "");
}

// Only without a signal: with one, the SNR tells how much the narrow span matters
TEST(AhrptPanelWarnsOfANarrowSpanWithoutASignal)
{
	AhrptHeaderTester tester;
	tester.Begin(1e6);
	CHECK(tester.PublishUntil([&] { return tester.panel.Warning() == "narrow span"; }));
	tester.End();
	CHECK_EQUAL(tester.panel.Warning(), "");
}
