// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RecordingText.hpp"
#include "modules/recorder/BasebandPanel.hpp"
#include "support/FakePanelHost.hpp"
#include "support/FakeRecordingDisk.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/TemporaryFolder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "support/UpdateUntil.hpp"

#include <imgui_bevel/Style.hpp>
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
	CHECK(tester.panel.ShowsRecording());
	std::string text = tester.gui.ReadText();
	CHECK(text.contains("00:00"));
	CHECK(text.contains("Full span · ci8 as received · 8 MS/s · "));
	CHECK(text.contains(" left"));
	CHECK(text.contains("{time}_{freq}_{rate}"));

	modules::BasebandSettings settings = tester.recorder.Settings();
	settings.format = BasebandFormat::Cf32;
	tester.recorder.SetSettings(settings);
	CHECK(tester.gui.ReadText().contains("Full span · cf32 · 8 MS/s · "));
	settings.format = BasebandFormat::Native;
	tester.recorder.SetSettings(settings);
	tester.source.recordStreamInfo = {.format = dsp::SampleFormat::Cf32, .sampleRate = 250e3, .decimation = 32,
		.effectiveBits = 10.5f};
	CHECK(tester.gui.ReadText().contains("Full span · ci16 · 250 kS/s · "));

	// The player without a file
	tester.source.recordStreamInfo.sampleRate = 0;
	tester.source.sampleRate = 0;
	text = tester.gui.ReadText();
	CHECK(text.contains("Full span"));
	CHECK(!text.contains("S/s"));
	CHECK(!text.contains(" left"));
	settings.capture = modules::BasebandCapture::Slice;
	tester.recorder.SetSettings(settings);
	CHECK(!tester.panel.Summary().contains("too narrow"));
}

TEST(BasebandPanelSetsTheSlice)
{
	BasebandPanelTester tester;
	modules::BasebandRecorder& recorder = tester.recorder;
	recorder.SetCenter(98e6, {});
	CHECK_EQUAL(tester.panel.Summary(), "full span");
	CHECK_EQUAL(tester.Rows().size(), 4u);
	const float captureRow = tester.Rows().at(0).y;
	const std::vector<ImVec2> captureKeys = tester.gui.FindControls({90, captureRow}, {240, captureRow});
	CHECK_EQUAL(captureKeys.size(), 2u);
	tester.gui.Click(captureKeys.at(1));
	CHECK(recorder.Settings().capture == modules::BasebandCapture::Slice);
	tester.gui.Frame();
	CHECK_EQUAL(tester.panel.Summary(), "slice 98.000");
	std::string text = tester.gui.ReadText();
	CHECK(text.contains("1 MS/s · ci16 · 4 MB/s"));
	CHECK(!text.contains("Disk"));

	const std::vector<ImVec2> rows = tester.Rows();
	CHECK_EQUAL(rows.size(), 6u);
	tester.gui.Click(rows.at(1));
	tester.gui.Type("100.725");
	CHECK_EQUAL(recorder.GetBand().center, 100.725e6);
	tester.gui.Click({900, 600});
	const std::vector<ImVec2> widthKeys = tester.gui.FindControls({90, rows[2].y}, {390, rows[2].y});
	CHECK_EQUAL(widthKeys.size(), modules::kSliceWidths.size());
	for (size_t i = 0; i < widthKeys.size(); ++i)
	{
		tester.gui.Click(widthKeys[i]);
		CHECK_EQUAL(recorder.Settings().sliceWidth, modules::kSliceWidths[i]);
	}
	CHECK((tester.PickEveryFormat(3) == std::vector{dsp::SampleFormat::Ci16, dsp::SampleFormat::Cf32}));
	CHECK(tester.gui.ReadText().contains("4 MS/s · cf32 · 32 MB/s"));

	tester.source.sampleRate = 2e6;
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Wider than the span, so it can't be recorded"));
	CHECK_EQUAL(tester.panel.Summary(), "slice 100.725 · span too narrow");
	tester.source.recordStreamInfo.sampleRate = 0;
	tester.gui.Frame();
	text = tester.gui.ReadText();
	CHECK(text.contains("Slice of the span"));
	CHECK(!text.contains("MB/s"));
	tester.gui.Click(captureKeys.at(0));
	CHECK(recorder.Settings().capture == modules::BasebandCapture::Full);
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
	tester.gui.Click(folder);
	const std::vector<ImVec2> options =
		tester.gui.FindControls({folder.x + 10, folder.y + 14}, {folder.x + 10, folder.y + 110});
	CHECK_EQUAL(options.size(), 3u);
	tester.gui.Click(options.at(2));
	CHECK(tester.host.askedForFolder == &tester.recorder);
	tester.gui.Click(rows[3]);
	tester.gui.Key(ImGuiKey_End);
	tester.gui.Type("_x");
	CHECK_EQUAL(tester.recorder.Settings().recordingName, "{time}_{freq}_{rate}_x");
}

// The panel tells everything about the recording, because the header of its open window doesn't
TEST(BasebandPanelShowsTheRecording)
{
	using State = modules::RecordingStatus::State;
	BasebandPanelTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImRect news(45, 0, 400, 33); // behind the time, above the capture keys
	CHECK(test::ImGuiTester::Extent(colors.accentText, news).GetWidth() < 0);
	tester.recorder.SetRecording(true);
	CHECK(tester.gui.ReadText().contains("armed"));
	tester.gui.Frame();
	CHECK(test::ImGuiTester::Extent(colors.accentText, news).GetWidth() > 20);

	const auto hasState = [&tester](State state) { return tester.recorder.GetRecordingStatus().state == state; };
	tester.source.recordStreamInfo.sampleRate = 1e6;
	tester.source.BeginRecordRun();
	// The writer sends 64 kB at a time to its disk thread
	CHECK(test::UpdateUntil(tester.recorder, [&]
	{
		tester.source.PublishRecordBlock({}, std::vector<std::byte>(2000));
		return tester.recorder.GetRecordingStatus().bytes > 0;
	}));
	CHECK(hasState(State::Recording));
	const std::string text = tester.gui.ReadText();
	const modules::RecordingStatus status = tester.recorder.GetRecordingStatus();
	CHECK(text.contains(modules::RecordingTimeText(status.seconds)));
	CHECK(text.contains(modules::ByteCountText(status.bytes)));

	{
		const std::scoped_lock lock(tester.disk->mutex);
		tester.disk->writeError = "Disk full";
	}
	tester.source.EndRecordRun();
	CHECK(test::UpdateUntil(tester.recorder, [&] { return hasState(State::Failed); }));
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Disk full, stopped"));
	CHECK(test::ImGuiTester::Extent(colors.warn, news).GetWidth() > 50);
}

TEST(BasebandPanelGreysOutWhatIsLocked)
{
	BasebandPanelTester tester;
	modules::BasebandRecorder& recorder = tester.recorder;
	recorder.SetSettings({.capture = modules::BasebandCapture::Slice});
	tester.gui.Frame();
	// The capture keys, the centre, the width keys, the format, the folder and the name
	const std::vector<ImVec2> rows = tester.Rows();
	CHECK_EQUAL(rows.size(), 6u);
	const auto canUse = [&]
	{
		std::vector<bool> canUse;
		for (const ImVec2 row : rows)
			canUse.push_back(tester.gui.CanUse(row));
		return canUse;
	};
	recorder.SetRecording(true);
	CHECK((canUse() == std::vector<bool>{true, true, true, true, true, true}));
	tester.source.status.state = modules::SourceState::Running;
	CHECK((canUse() == std::vector<bool>{false, false, false, false, true, true}));
	recorder.SetRecording(false);
	CHECK((canUse() == std::vector<bool>{true, true, true, true, true, true}));
}
