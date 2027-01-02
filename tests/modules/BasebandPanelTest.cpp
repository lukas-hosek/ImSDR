// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/recorder/BasebandPanel.hpp"
#include "support/FakePanelHost.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/RecordingRowsTester.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"

#include <set>

using modules::BasebandFormat;

struct BasebandPanelTester
{
	BasebandPanelTester()
	{
		recorder.SetInput(&source);
		recorder.SetRecordingFolder(folder.Path());
	}

	~BasebandPanelTester() { recorder.SetInput(nullptr); }

	modules::ModuleContext& Context()
	{
		app.context.openRecordingFile = test::OpenFakeRecordingFile;
		return app.context;
	}
	// The controls that can be used, from the top: the capture keys, then the fields for the format, folder and name
	std::vector<ImVec2> Rows() { return gui.FindControls({110, 0}, {110, 400}); }
	// What the entries of the list of formats do, by picking every one
	std::vector<dsp::SampleFormat> PickEveryFormat(size_t formatRow = 1)
	{
		std::vector<dsp::SampleFormat> picked;
		for (size_t row = 0;; ++row)
		{
			const ImVec2 field = Rows().at(formatRow);
			gui.Click(field);
			const std::vector<ImVec2> options =
				gui.FindControls({field.x + 10, field.y + 14}, {field.x + 10, field.y + 110});
			if (row >= options.size())
			{
				gui.Click({900, 600});
				return picked;
			}
			gui.Click(options[row]);
			picked.push_back(recorder.FileFormat());
		}
	}

	const test::TemporaryFolder folder;
	test::FakeRecordingDiskScope disk;
	test::TestContext app;
	std::set<test::FakeSource*> instances;
	test::FakeSource source{"1", instances};
	modules::BasebandRecorder recorder{Context()};
	test::FakePanelHost host;
	modules::BasebandPanel panel{recorder, host};
	test::ImGuiTester gui{[this]
	{
		recorder.Update();
		panel.DrawBody();
	}};
};

TEST(BasebandPanelTellsWhatWouldBeRecorded)
{
	BasebandPanelTester tester;
	CHECK_EQUAL(tester.panel.Title(), "BASEBAND");
	std::string text = tester.gui.ReadText();
	CHECK(!text.contains("00:00"));
	CHECK(text.contains("ci8 as received · 8 MS/s · "));
	CHECK(!text.contains("Full span"));
	CHECK(text.contains(" left"));
	CHECK(text.contains("{date} {time} {rate} {freq}"));

	modules::BasebandSettings settings = tester.recorder.Settings();
	settings.format = BasebandFormat::Cf32;
	tester.recorder.SetSettings(settings);
	CHECK(tester.gui.ReadText().contains("cf32 · 8 MS/s · "));
	settings.format = BasebandFormat::Native;
	tester.recorder.SetSettings(settings);
	tester.source.recordStreamInfo = {.format = dsp::SampleFormat::Cf32, .sampleRate = 250e3, .decimation = 32,
		.effectiveBits = 10.5f};
	CHECK(tester.gui.ReadText().contains("ci16 · 250 kS/s · "));

	// The player without a file
	tester.source.recordStreamInfo.sampleRate = 0;
	tester.source.sampleRate = 0;
	text = tester.gui.ReadText();
	CHECK(!text.contains("ci8"));
	CHECK(!text.contains("S/s"));
	CHECK(!text.contains(" left"));
	settings.capture = modules::BasebandCapture::Slice;
	tester.recorder.SetSettings(settings);
	CHECK(tester.panel.Warning().empty());
}

TEST(BasebandPanelSetsTheSlice)
{
	BasebandPanelTester tester;
	modules::BasebandRecorder& recorder = tester.recorder;
	recorder.SetCenter(100.725e6, {});
	CHECK_EQUAL(tester.Rows().size(), 4u);
	const float captureRow = tester.Rows().at(0).y;
	const std::vector<ImVec2> captureKeys = tester.gui.FindControls({90, captureRow}, {240, captureRow});
	CHECK_EQUAL(captureKeys.size(), 2u);
	tester.gui.Click(captureKeys.at(1));
	CHECK(recorder.Settings().capture == modules::BasebandCapture::Slice);
	tester.gui.Frame();
	std::string text = tester.gui.ReadText();
	CHECK(text.contains("1 MS/s · ci16 · 4 MB/s"));
	CHECK(!text.contains("Disk"));

	// No field for the centre: the second dial in the top bar tunes it
	const std::vector<ImVec2> rows = tester.Rows();
	CHECK_EQUAL(rows.size(), 5u);
	CHECK(!text.contains("Centre"));
	const std::vector<ImVec2> widthKeys = tester.gui.FindControls({90, rows[1].y}, {390, rows[1].y});
	CHECK_EQUAL(widthKeys.size(), modules::kSliceWidths.size());
	for (size_t i = 0; i < widthKeys.size(); ++i)
	{
		tester.gui.Click(widthKeys[i]);
		CHECK_EQUAL(recorder.Settings().sliceWidth, modules::kSliceWidths[i]);
	}
	CHECK((tester.PickEveryFormat(2) == std::vector{dsp::SampleFormat::Ci16, dsp::SampleFormat::Cf32}));
	CHECK(tester.gui.ReadText().contains("8 MS/s · cf32 · 64 MB/s"));

	// Wider than the span, it has no rate, but the rows stay where they are
	CHECK(tester.panel.Warning().empty());
	const std::vector<ImVec2> rowsWithRate = tester.Rows();
	tester.source.sampleRate = 2e6;
	tester.gui.Frame();
	CHECK_EQUAL(tester.panel.Warning(), "span too narrow");
	text = tester.gui.ReadText();
	CHECK(text.contains("Slice of the span"));
	CHECK(!text.contains("MB/s"));
	CHECK_EQUAL(tester.Rows().back().y, rowsWithRate.back().y);
	tester.source.recordStreamInfo.sampleRate = 0;
	tester.gui.Frame();
	text = tester.gui.ReadText();
	CHECK(text.contains("Slice of the span"));
	CHECK(!text.contains("MB/s"));
	tester.gui.Click(captureKeys.at(0));
	CHECK(recorder.Settings().capture == modules::BasebandCapture::Full);
	CHECK(tester.panel.Warning().empty());
}

TEST(BasebandPanelOffersTheFormatsOfTheStream)
{
	using enum dsp::SampleFormat;
	using Formats = std::vector<dsp::SampleFormat>;
	BasebandPanelTester tester;
	CHECK((tester.PickEveryFormat() == Formats{Ci8, Ci16, Cf32}));
	// One of them would be the same as native
	tester.source.recordStreamInfo.format = Ci16;
	CHECK((tester.PickEveryFormat() == Formats{Ci16, Cf32}));
	tester.source.recordStreamInfo.format = Cf32;
	CHECK((tester.PickEveryFormat() == Formats{Cf32, Ci16}));
	// Decimated samples have no format of their own
	tester.source.recordStreamInfo.decimation = 4;
	CHECK((tester.PickEveryFormat() == Formats{Ci16, Cf32}));
}

TEST(BasebandPanelSetsTheFolderAndTheName)
{
	BasebandPanelTester tester;
	const std::vector<ImVec2> rows = tester.Rows();
	CHECK_EQUAL(rows.size(), 4u);
	const ImVec2 folder = rows[2];
	CHECK(tester.recorder.RecordingFolder() == tester.folder.Path());
	tester.gui.Click(folder);
	test::EmptyTextField(tester.gui);
	CHECK(tester.recorder.Settings().recordingFolder.empty());
	tester.gui.Type("/iq/{date}");
	CHECK(tester.recorder.RecordingFolder() == "/iq/{date}");
	const std::vector<ImVec2> controls = tester.gui.FindControls(folder, {999, folder.y});
	CHECK_EQUAL(controls.size(), 2u);
	tester.gui.Click(controls.back());
	CHECK(tester.host.askedForFolder == &tester.recorder);
	test::CheckMacroTooltips(tester.gui, tester.recorder, folder, rows[3], tester.recorder.Settings().recordingName);
	tester.gui.Click(rows[3]);
	tester.gui.Key(ImGuiKey_End);
	tester.gui.Type("_x");
	CHECK_EQUAL(tester.recorder.Settings().recordingName, "{date} {time} {rate} {freq}_x");
}

TEST(BasebandPanelGreysOutWhatIsLocked)
{
	BasebandPanelTester tester;
	modules::BasebandRecorder& recorder = tester.recorder;
	recorder.SetSettings({.capture = modules::BasebandCapture::Slice});
	tester.gui.Frame();
	// The capture keys, the width keys, the format, the folder and the name
	const std::vector<ImVec2> rows = tester.Rows();
	CHECK_EQUAL(rows.size(), 5u);
	const auto canUse = [&]
	{
		std::vector<bool> canUse;
		for (const ImVec2 row : rows)
			canUse.push_back(tester.gui.CanUse(row));
		return canUse;
	};
	recorder.SetRecording(true);
	CHECK((canUse() == std::vector<bool>{true, true, true, true, true}));
	tester.source.status.state = modules::SourceState::Running;
	CHECK((canUse() == std::vector<bool>{false, false, false, true, true}));
	recorder.SetRecording(false);
	CHECK((canUse() == std::vector<bool>{true, true, true, true, true}));
}
