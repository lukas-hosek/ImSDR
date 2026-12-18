// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/QuitDialog.hpp"

#include <imgui_bevel/Style.hpp>
#include <string>
#include <vector>

using RecordingState = modules::RecordingStatus::State;

struct QuitDialogTester
{
	void Wait(double seconds)
	{
		for (const double end = ImGui::GetTime() + seconds; ImGui::GetTime() < end;)
			gui.Frame();
	}

	bool IsShown() { return gui.ReadText().find("FINISHING RECORDINGS") != std::string::npos; }

	std::vector<engine::FinishingRecording> recordings{
		{"Radio 2", {.state = RecordingState::Finishing, .bytesWaiting = 4'000'000, .fileName = "Radio 2.wav"}},
		{"Baseband", {.state = RecordingState::Recording, .bytesWaiting = 100'000'000, .fileName = "x.sigmf-data"}}};
	bool isQuitPressed = false;
	ui::QuitDialog dialog;
	test::ImGuiTester gui{[this] { isQuitPressed |= dialog.Render(ImRect(0, 0, 1000, 700), recordings); }};
};

TEST(QuitDialogShowsWhatIsStillToBeWritten)
{
	QuitDialogTester tester;
	// Not at once: most files are written by then
	tester.Wait(0.2);
	CHECK(!tester.IsShown());
	tester.Wait(0.2);
	CHECK(tester.IsShown());
	tester.recordings[1].status.bytesWaiting = 38'000'000;
	tester.recordings[1].status.state = RecordingState::Finishing;
	tester.recordings[0].status = {.state = RecordingState::Off, .fileName = "Radio 2.wav"};
	const std::string text = tester.gui.ReadText();
	CHECK(text.find("Radio 2 Radio 2.wav done") != std::string::npos);
	CHECK(text.find("Baseband x.sigmf-data 38.0 MB left") != std::string::npos);
	CHECK(text.find("both files are written") != std::string::npos);
	// In the middle of the window
	const ImRect frame = test::ImGuiTester::Extent(bevel::GetStyle().colors.popoverBg);
	CHECK_NEAR(frame.GetCenter().x, 500, 1);
	CHECK_NEAR(frame.GetCenter().y, 350, 1);

	// It stays until the app ends, so that it doesn't vanish a moment earlier
	tester.recordings[1].status = {.state = RecordingState::Off, .fileName = "x.sigmf-data"};
	tester.Wait(0.1);
	CHECK(tester.IsShown());
	CHECK(!tester.isQuitPressed);
}

TEST(QuitDialogStaysAwayWhenNothingIsWritten)
{
	QuitDialogTester tester;
	// Done in time, while the radio still takes a while to stop
	for (engine::FinishingRecording& recording : tester.recordings)
		recording.status = {.state = RecordingState::Off, .fileName = "x"};
	tester.Wait(1);
	CHECK(!tester.IsShown());
	tester.recordings.clear();
	tester.Wait(1);
	CHECK(!tester.IsShown());
}

TEST(QuitDialogTellsWhatFailed)
{
	QuitDialogTester tester;
	tester.recordings.erase(tester.recordings.begin());
	tester.Wait(0.4);
	const auto amber = [] { return test::ImGuiTester::Extent(bevel::GetStyle().colors.warn); };
	CHECK(amber().Min.x > amber().Max.x);
	tester.recordings[0].status = {.state = RecordingState::Failed, .fileName = "x", .error = "Disk full, stopped"};
	const std::string text = tester.gui.ReadText();
	CHECK(text.find("Baseband x Disk full, stopped") != std::string::npos);
	CHECK(text.find("the file is written") != std::string::npos);
	CHECK(amber().Min.x < amber().Max.x);
}

// The meter shows how much of what was left is written
TEST(QuitDialogMeasuresFromTheStartOfQuitting)
{
	QuitDialogTester tester;
	tester.recordings.erase(tester.recordings.begin());
	tester.Wait(0.4);
	const auto filledPart = [&tester]
	{
		tester.gui.Frame();
		const ImRect well = test::ImGuiTester::Extent(bevel::GetStyle().colors.wellFill);
		int filled = 0;
		for (float x = well.Min.x + 0.5f; x < well.Max.x; ++x)
			filled += test::ImGuiTester::ColorAt({x, well.GetCenter().y}) != bevel::GetStyle().colors.wellFill;
		return static_cast<float>(filled) / well.GetWidth();
	};
	CHECK_NEAR(filledPart(), 0, 0.01);
	tester.recordings[0].status.bytesWaiting = 25'000'000;
	CHECK_NEAR(filledPart(), 0.75, 0.01);
	tester.recordings[0].status.state = RecordingState::Off;
	CHECK_NEAR(filledPart(), 1, 0.01);
}

TEST(QuitDialogLetsTheUserQuitAtOnce)
{
	QuitDialogTester tester;
	tester.Wait(0.4);
	const ImRect frame = test::ImGuiTester::Extent(bevel::GetStyle().colors.popoverBg);
	// The only control, at the right end of the last row
	const std::vector<ImVec2> controls = tester.gui.FindControls(
		{frame.Max.x - 40, frame.GetCenter().y}, {frame.Max.x - 40, frame.Max.y - 4});
	CHECK_EQUAL(controls.size(), 1u);
	tester.gui.Click(controls[0]);
	CHECK(tester.isQuitPressed);
}
