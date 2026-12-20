// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/FakeDemodulator.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/ModuleWindow.hpp"
#include "ui/RecordingLook.hpp"

#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Style.hpp>

using RecordingState = modules::RecordingStatus::State;

class RecordingTestPanel final : public modules::IModulePanel
{
public:
	std::string Title() const override { return "FAKE"; }
	std::string Summary() const override { return "its summary"; }
	bevel::IconPainter RailIcon() const override { return bevel::icons::DrawCog; }
	void DrawBody() override { ImGui::TextUnformatted("body"); }
	bool HasSettings() const override { return true; }
	void DrawSettings() override { ImGui::TextUnformatted("settings"); }
	bool ShowsRecordedBytes() const override { return showsRecordedBytes; }

	bool showsRecordedBytes = false;
};

struct ModuleWindowTester
{
	ModuleWindowTester() { module.isRecordable = true; }

	// The keys in the header, from the left
	std::vector<ImVec2> HeaderKeys()
	{
		gui.MoveTo({0, 0});
		std::vector<ImVec2> found = gui.FindControls({kLeft + 100, kTop + 15}, {kLeft + kWidth, kTop + 15});
		// The rest of the header comes first, which selects the window
		found.erase(found.begin());
		return found;
	}
	void SetState(RecordingState state)
	{
		module.recording.state = state;
		gui.Frame();
	}
	static bool LooksOn(ImVec2 key)
	{
		const ImRect around(key.x - 40, key.y - 10, key.x + 40, key.y + 10);
		return test::ImGuiTester::Extent(bevel::GetStyle().colors.keyFaceOn, around).GetWidth() > 30;
	}

	static constexpr float kLeft = 10;
	static constexpr float kTop = 10;
	static constexpr float kWidth = 330;

	test::FakeDemodulator module{test::FakeDemodulator::kTypeId, 2};
	std::unique_ptr<RecordingTestPanel> ownedPanel = std::make_unique<RecordingTestPanel>();
	RecordingTestPanel& panel = *ownedPanel;
	ui::ModuleWindow window{module, std::move(ownedPanel), 2};
	bool showsRail = false;
	bevel::KeySpec railKey;
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorPos({kLeft, kTop});
		ImGui::BeginChild("column", ImVec2(kWidth, 400));
		(void)window.Render(ImRect(400, 0, 990, 690), false);
		ImGui::EndChild();
		railKey = window.RailKey();
	}};
};

TEST(ModuleWindowHasRecBeforeItsOtherKeys)
{
	ModuleWindowTester tester;
	const std::vector<ImVec2> keys = tester.HeaderKeys();
	CHECK_EQUAL(keys.size(), 3u);
	// REC is the widest
	CHECK(keys[1].x - keys[0].x > keys[2].x - keys[1].x);
	tester.gui.Click(keys[0]);
	CHECK(tester.module.recordingPresses == std::vector<bool>{true});
	CHECK(!tester.gui.ReadText().contains("settings"));
	tester.gui.Click(keys[1]);
	CHECK(tester.gui.ReadText().contains("settings"));
	tester.gui.Key(ImGuiKey_Escape);

	// Armed and recording, it looks pressed, and a press releases it
	for (const RecordingState state : {RecordingState::Armed, RecordingState::Recording})
	{
		tester.module.recordingPresses.clear();
		tester.SetState(state);
		CHECK(ModuleWindowTester::LooksOn(tester.HeaderKeys().at(0)));
		tester.gui.Click(tester.HeaderKeys().at(0));
		CHECK(tester.module.recordingPresses == std::vector<bool>{false});
	}
	for (const RecordingState state : {RecordingState::Off, RecordingState::Finishing, RecordingState::Failed})
	{
		tester.module.recordingPresses.clear();
		tester.SetState(state);
		CHECK(!ModuleWindowTester::LooksOn(tester.HeaderKeys().at(0)));
		tester.gui.Click(tester.HeaderKeys().at(0));
		CHECK(tester.module.recordingPresses == std::vector<bool>{true});
	}

	// While it can't record, REC is greyed out, unless a press has to be taken back
	tester.module.canRecord = false;
	tester.module.recordingPresses.clear();
	const ImVec2 rec = keys[0];
	tester.SetState(RecordingState::Off);
	tester.gui.Click(rec);
	CHECK(tester.module.recordingPresses.empty());
	tester.SetState(RecordingState::Armed);
	tester.gui.Click(rec);
	CHECK(tester.module.recordingPresses == std::vector<bool>{false});
	tester.module.canRecord = true;
	tester.SetState(RecordingState::Off);

	// A module that never records has no REC
	tester.module.isRecordable = false;
	tester.gui.Frame();
	CHECK_EQUAL(tester.HeaderKeys().size(), 2u);
	tester.module.recordingPresses.clear();
	tester.gui.Click(tester.HeaderKeys().at(0));
	CHECK(tester.module.recordingPresses.empty());
}

TEST(ModuleWindowShowsTheRecordingInItsSummary)
{
	ModuleWindowTester tester;
	// Folded
	tester.gui.Click({ModuleWindowTester::kLeft + 15, ModuleWindowTester::kTop + 15});
	CHECK(tester.gui.ReadText().contains("its summary"));
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImRect header(ModuleWindowTester::kLeft + 50, ModuleWindowTester::kTop, ModuleWindowTester::kLeft + 200,
		ModuleWindowTester::kTop + 30);
	CHECK(test::ImGuiTester::Extent(colors.mutedText, header).GetWidth() > 50);

	tester.SetState(RecordingState::Armed);
	CHECK(tester.gui.ReadText().contains("armed · its summary"));
	CHECK(test::ImGuiTester::Extent(colors.accentText, header).GetWidth() > 50);

	tester.module.recording.seconds = 221.7;
	tester.SetState(RecordingState::Recording);
	CHECK(tester.gui.ReadText().contains("03:41 · its summary"));
	CHECK(test::ImGuiTester::Extent(colors.accentText, header).GetWidth() > 50);

	// Failed, REC and the summary are amber until the next press
	tester.module.recording.error = "Disk full, stopped";
	tester.SetState(RecordingState::Failed);
	CHECK(tester.gui.ReadText().contains("Disk full, stopped"));
	CHECK(!tester.gui.ReadText().contains("its summary"));
	CHECK(test::ImGuiTester::Extent(colors.warn, header).GetWidth() > 50);
	const ImVec2 rec = tester.HeaderKeys().at(0);
	const ImRect recKey(rec.x - 30, rec.y - 10, rec.x + 30, rec.y + 10);
	CHECK(test::ImGuiTester::Extent(colors.warn, recKey).GetWidth() > 20);

	tester.SetState(RecordingState::Off);
	CHECK(tester.gui.ReadText().contains("its summary"));
	CHECK(test::ImGuiTester::Extent(colors.warn).GetWidth() < 0);

	// Open, the header tells only the recording
	tester.gui.Click({ModuleWindowTester::kLeft + 15, ModuleWindowTester::kTop + 15});
	CHECK(!tester.gui.ReadText().contains("its summary"));
	tester.SetState(RecordingState::Armed);
	CHECK(tester.gui.ReadText().contains("armed"));
	CHECK(!tester.gui.ReadText().contains("its summary"));
	tester.SetState(RecordingState::Recording);
	CHECK(tester.gui.ReadText().contains("03:41"));
	CHECK(!tester.gui.ReadText().contains("its summary"));
	CHECK(test::ImGuiTester::Extent(colors.accentText, header).GetWidth() > 20);
	tester.SetState(RecordingState::Failed);
	CHECK(tester.gui.ReadText().contains("Disk full, stopped"));
	CHECK(test::ImGuiTester::Extent(colors.warn, header).GetWidth() > 50);

	// With how much it has written, if the panel wants it
	tester.panel.showsRecordedBytes = true;
	tester.module.recording.bytes = 4'400'000'000;
	tester.SetState(RecordingState::Recording);
	CHECK(tester.gui.ReadText().contains("03:41 · 4.4 GB"));
	CHECK(!tester.gui.ReadText().contains("its summary"));
	tester.gui.Click({ModuleWindowTester::kLeft + 15, ModuleWindowTester::kTop + 15});
	CHECK(tester.gui.ReadText().contains("03:41 · 4.4 GB · its summary"));
}

TEST(ModuleWindowPutsARedDotOnItsRailKeyWhileRecording)
{
	ModuleWindowTester tester;
	CHECK_EQUAL(tester.railKey.dot, 0u);
	CHECK_EQUAL(tester.railKey.badge, "2");
	tester.SetState(RecordingState::Armed);
	CHECK_EQUAL(tester.railKey.dot, 0u);
	tester.SetState(RecordingState::Recording);
	CHECK_EQUAL(tester.railKey.dot, ui::kRecordingRed);
	tester.SetState(RecordingState::Failed);
	CHECK_EQUAL(tester.railKey.dot, 0u);
}

