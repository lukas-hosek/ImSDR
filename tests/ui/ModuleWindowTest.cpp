// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/FakeDemodulator.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/ModuleWindow.hpp"
#include "ui/RecordingLook.hpp"

#include <algorithm>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Style.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using RecordingState = modules::RecordingStatus::State;

class RecordingTestPanel final : public modules::IModulePanel
{
public:
	std::string Title() const override { return title; }
	std::string Warning() const override { return warning; }
	std::string Summary() const override { return "its summary"; }
	bevel::IconPainter RailIcon() const override { return bevel::icons::DrawCog; }
	void DrawBody() override { ImGui::TextUnformatted("body"); }
	bool HasSettings() const override { return true; }
	void DrawSettings() override { ImGui::TextUnformatted("settings"); }
	std::string DescribeRecording(const modules::RecordingStatus& recording) const override
	{
		return description.empty() ? IModulePanel::DescribeRecording(recording) : description;
	}
	bool HasNumber() const override { return hasNumber; }

	std::string title = "FAKE";
	std::string description; // instead of the usual one
	bool hasNumber = true;
	std::string warning;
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
	float width = kWidth;
	bool isSelected = false;
	bool isFlownOut = false; // instead of docked, at the same place
	bool wasFlownOut = false;
	bevel::KeySpec railKey;
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorPos({kLeft, kTop});
		ImGui::BeginChild("column", ImVec2(width, 400));
		if (isFlownOut)
		{
			if (!std::exchange(wasFlownOut, true))
				window.OpenFlyout();
			window.RenderFlyout(ImRect(kLeft, kTop, 990, 690), {0, kTop + 15}, kWidth, isSelected);
		}
		else
			(void)window.Render(ImRect(400, 0, 990, 690), isSelected);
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

TEST(ModuleWindowShowsOneTextInItsHeader)
{
	ModuleWindowTester tester;
	const ImVec2 chevron(ModuleWindowTester::kLeft + 15, ModuleWindowTester::kTop + 15);
	const ImRect header(ModuleWindowTester::kLeft + 55, ModuleWindowTester::kTop, ModuleWindowTester::kLeft + 200,
		ModuleWindowTester::kTop + 30);
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const std::vector<std::string> texts = {
		"its summary", "its warning", "armed", "03:41 · 4.4 GB", "Disk full, stopped"};
	// Whether the header has this text in this colour, and none of the others
	const auto showsOnly = [&](std::string_view expected, ImU32 color)
	{
		const std::string shown = tester.gui.ReadText();
		return std::ranges::all_of(texts, [&](const std::string& text)
			{ return shown.contains(text) == (text == expected); }) &&
			test::ImGuiTester::Extent(color, header).GetWidth() > 20;
	};
	const auto showsNothing = [&]
	{
		const std::string shown = tester.gui.ReadText();
		return std::ranges::none_of(texts, [&](const std::string& text) { return shown.contains(text); });
	};
	tester.module.recording.seconds = 221.7;
	tester.module.recording.bytes = 4'400'000'000;
	tester.module.recording.error = "Disk full, stopped";

	for (const bool isOpen : {true, false})
	{
		CHECK_EQUAL(tester.window.IsOpen(), isOpen);
		tester.panel.warning.clear();
		tester.SetState(RecordingState::Off);
		// The summary stands in for the content
		CHECK(isOpen ? showsNothing() : showsOnly("its summary", colors.mutedText));
		tester.SetState(RecordingState::Armed);
		CHECK(showsOnly("armed", colors.accentText));
		tester.SetState(RecordingState::Recording);
		CHECK(showsOnly("03:41 · 4.4 GB", colors.accentText));
		tester.SetState(RecordingState::Finishing);
		CHECK(showsOnly("03:41 · 4.4 GB", colors.accentText));

		tester.SetState(RecordingState::Failed);
		CHECK(showsOnly("Disk full, stopped", colors.warn));
		const ImVec2 rec = tester.HeaderKeys().at(0);
		const ImRect recKey(rec.x - 30, rec.y - 10, rec.x + 30, rec.y + 10);
		CHECK(test::ImGuiTester::Extent(colors.warn, recKey).GetWidth() > 20);

		// Only a failed recording matters more than the warning
		tester.panel.warning = "its warning";
		tester.gui.Frame();
		CHECK(showsOnly("Disk full, stopped", colors.warn));
		for (const RecordingState state : {RecordingState::Off, RecordingState::Armed, RecordingState::Recording,
				RecordingState::Finishing})
		{
			tester.SetState(state);
			CHECK(showsOnly("its warning", colors.warn));
		}
		tester.gui.Click(chevron);
	}

	// Also without REC
	tester.module.isRecordable = false;
	tester.gui.Frame();
	CHECK(showsOnly("its warning", colors.warn));
	tester.panel.warning.clear();
	tester.gui.Frame();
	CHECK(showsNothing());
}

// Flown out of the rail, it looks like the docked window, but for the chevron and the key that removes it
TEST(ModuleWindowFliesOutWithTheSameHeader)
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImRect header(ModuleWindowTester::kLeft, ModuleWindowTester::kTop,
		ModuleWindowTester::kLeft + ModuleWindowTester::kWidth, ModuleWindowTester::kTop + 30);
	const std::vector<ImVec2> dockedKeys = ModuleWindowTester().HeaderKeys();
	ModuleWindowTester flownOut;
	flownOut.isFlownOut = true;
	flownOut.gui.Frame();
	CHECK(flownOut.gui.ReadText().contains("body"));
	CHECK(!flownOut.gui.ReadText().contains("its summary"));

	flownOut.module.recording.seconds = 221.7;
	flownOut.module.recording.bytes = 4'400'000'000;
	flownOut.module.recording.error = "Disk full, stopped";
	flownOut.SetState(RecordingState::Armed);
	CHECK(flownOut.gui.ReadText().contains("armed"));
	flownOut.SetState(RecordingState::Recording);
	CHECK(flownOut.gui.ReadText().contains("03:41 · 4.4 GB"));
	CHECK(test::ImGuiTester::Extent(colors.accentText, header).GetWidth() > 50);
	flownOut.SetState(RecordingState::Failed);
	CHECK(flownOut.gui.ReadText().contains("Disk full, stopped"));
	CHECK(test::ImGuiTester::Extent(colors.warn, header).GetWidth() > 50);
	flownOut.SetState(RecordingState::Off);
	flownOut.panel.warning = "its warning";
	flownOut.gui.Frame();
	CHECK(flownOut.gui.ReadText().contains("its warning"));
	flownOut.panel.warning.clear();

	// The title of the selected module, which nothing else has this colour
	CHECK(test::ImGuiTester::Extent(colors.accentText, header).GetWidth() < 0);
	flownOut.isSelected = true;
	flownOut.gui.Frame();
	CHECK(test::ImGuiTester::Extent(colors.accentText, header).GetWidth() > 15);

	const std::vector<ImVec2> keys = flownOut.HeaderKeys();
	CHECK_EQUAL(dockedKeys.size(), 3u);
	CHECK_EQUAL(keys.size(), 2u);
	CHECK_EQUAL(keys.at(0).y, dockedKeys.at(0).y);
	CHECK_EQUAL(keys.at(1).x, dockedKeys.at(2).x);
	flownOut.gui.Click(keys.at(0));
	CHECK(flownOut.module.recordingPresses == std::vector<bool>{true});
	flownOut.gui.Click(keys.at(1));
	CHECK(flownOut.gui.ReadText().contains("settings"));
	CHECK(flownOut.gui.ReadText().contains("body"));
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
	// A module can go without the number
	tester.panel.hasNumber = false;
	tester.gui.Frame();
	CHECK_EQUAL(tester.railKey.badge, "");
}

// As with the MetOp AHRPT decoder
TEST(ModuleWindowHasRoomForARecordingBesideALongTitle)
{
	ModuleWindowTester tester;
	tester.panel.title = "MetOp AHRPT";
	tester.panel.description = "14:11 · 351 MB";
	const auto textIn = [&tester](float width)
	{
		tester.width = width;
		tester.gui.Frame();
		tester.SetState(RecordingState::Recording);
		return test::ImGuiTester::Extent(bevel::GetStyle().colors.accentText, ImRect(ModuleWindowTester::kLeft,
			ModuleWindowTester::kTop, ModuleWindowTester::kLeft + width - 105, ModuleWindowTester::kTop + 30));
	};
	const bevel::Fonts& fonts = bevel::GetStyle().fonts;
	const auto widthOf = [&fonts](const char* text)
	{
		return fonts.regular->CalcTextSizeA(fonts.captionSize, 1000, 0, text).x;
	};
	const ImRect alone = textIn(400);
	CHECK_NEAR(alone.GetWidth(), widthOf("14:11 · 351 MB"), 2);
	// The sidebar's usual width, without and with a scroll bar
	CHECK_NEAR(textIn(330).GetWidth(), alone.GetWidth(), 0.1);
	const ImRect beside = textIn(315);
	CHECK_NEAR(beside.GetWidth(), alone.GetWidth(), 0.1);
	CHECK(beside.Min.x < alone.Min.x);
	// The narrowest one with a scroll bar still has room for the time
	const ImRect narrow = textIn(285);
	CHECK(narrow.GetWidth() < alone.GetWidth());
	CHECK(narrow.GetWidth() > widthOf("14:11 · "));
}

