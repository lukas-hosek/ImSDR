// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "ui/ConverterPicker.hpp"

using Mixing = dsp::Converter::Mixing;

static const engine::SourceId kSdr = {"fake", "1"};
static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

// The key is in the top left corner, and the popover fills the width that it wants from the left edge on
struct ConverterPickerTester
{
	void ClickKey() { gui.Click({20, 20}); }
	void ClickRow(int index) { gui.Click({200, kListTop + 22 * (static_cast<float>(index) + 0.5f)}); }
	// Further down, the place depends on the length of the list
	void EnterLo(const char* text, int rowCount)
	{
		gui.Click({150, kListTop + 22 * static_cast<float>(rowCount) + 45});
		gui.Type(text);
		gui.Key(ImGuiKey_Enter);
	}
	void ClickMixing(int key, int rowCount)
	{
		gui.Click({145 + 78 * static_cast<float>(key), kListTop + 22 * static_cast<float>(rowCount) + 76});
	}
	// In the lower right corner of the popover
	void ClickSave(int rowCount) { gui.Click(SaveButton(rowCount)); }
	ImVec2 SaveButton(int rowCount) const { return {360, kListTop + 22 * static_cast<float>(rowCount) + 150}; }
	// Of one of the user's own
	void ClickCross(int row)
	{
		const float y = kListTop + 22 * (static_cast<float>(row) + 0.5f);
		gui.Click(gui.FindControls({200, y}, {430, y}).at(1));
	}
	void Wait()
	{
		for (int frame = 0; frame < 30; ++frame)
			gui.Frame();
	}
	bool IsOpen() const { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); }

	static constexpr float kListTop = 117;

	std::set<test::FakeSource*> fakes;
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kSdr};
	ui::ConverterPicker picker{receiver};
	test::ImGuiTester gui{[this]
	{
		ImGui::SetCursorPos({8, 8});
		picker.Render(ImRect(8, 88, 992, 692));
	}};
};

TEST(ConverterIsPickedFromTheList)
{
	ConverterPickerTester tester;
	tester.ClickRow(1);
	CHECK(tester.receiver.Converter() == dsp::Converter());
	tester.ClickKey();
	CHECK(tester.IsOpen());
	const dsp::Converter expected[] = {{}, {Mixing::SdrMinusLo, 125e6}, {Mixing::SdrMinusLo, 120e6},
		{Mixing::SdrPlusLo, 1500e6}, {Mixing::SdrPlusLo, 9750e6}, {Mixing::SdrPlusLo, 10'600e6}};
	for (const int row : {1, 2, 3, 4, 5, 0})
	{
		tester.ClickRow(row);
		CHECK(tester.receiver.Converter() == expected[row]);
		CHECK_EQUAL(tester.receiver.TunerFrequency(), 100e6);
		CHECK(tester.IsOpen());
	}
}

TEST(ConverterIsEnteredByHand)
{
	ConverterPickerTester tester;
	tester.ClickKey();
	// Without a converter, an LO needs one
	tester.EnterLo("1278.5", 6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 1278.5e6}));
	// The list has another row now
	tester.ClickMixing(2, 7);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::LoMinusSdr, 1278.5e6}));
	tester.ClickMixing(1, 7);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrMinusLo, 1278.5e6}));
	tester.ClickRow(6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrMinusLo, 1278.5e6}));

	// Back to one that the list knows, and the row is gone
	tester.EnterLo("125", 7);
	tester.ClickMixing(0, 6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 125e6}));
	tester.EnterLo("-1", 7);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 0}));
	CHECK_EQUAL(tester.receiver.TunerFrequency(), 100e6);
}

TEST(ConverterIsSavedAsAPreset)
{
	ConverterPickerTester tester;
	const engine::ConverterPresets& presets = tester.receiver.ConverterPresets();
	tester.ClickKey();
	// There is nothing to save yet, nor with one of the list
	CHECK(!tester.gui.CanUse(tester.SaveButton(6)));
	tester.ClickRow(4);
	CHECK(!tester.gui.CanUse(tester.SaveButton(6)));

	tester.EnterLo("1278.5", 6);
	CHECK(tester.gui.ReadText().contains("Manual unsaved"));
	tester.ClickSave(7);
	CHECK_EQUAL(presets.Own().size(), 1u);
	CHECK(tester.gui.ReadText().contains("LO 1278.5 MHz"));
	CHECK(!tester.gui.ReadText().contains("Manual unsaved"));
	tester.gui.Type("Dish");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(presets.Own()[0].name, "Dish");
	CHECK(presets.Own()[0].converter == (dsp::Converter{Mixing::SdrPlusLo, 1278.5e6}));
	CHECK(tester.gui.ReadText().contains("Dish yours"));
	CHECK(!tester.gui.CanUse(tester.SaveButton(7)));

	// Like the others from now on
	tester.ClickRow(0);
	CHECK(tester.receiver.Converter() == dsp::Converter());
	tester.ClickRow(6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 1278.5e6}));

	// What is typed when the popover closes counts
	tester.ClickMixing(1, 7);
	tester.ClickSave(8);
	tester.gui.Type("Second");
	tester.gui.Click({800, 600});
	CHECK(!tester.IsOpen());
	CHECK_EQUAL(presets.Own()[1].name, "Second");
	// Also if something else closes it, such as a dialog that opens
	tester.ClickKey();
	tester.ClickMixing(2, 8);
	tester.ClickSave(9);
	tester.gui.Type("Third");
	ImGui::ClosePopupToLevel(0, false);
	tester.gui.Frame();
	CHECK_EQUAL(presets.Own()[2].name, "Third");
}

TEST(ConverterPresetIsRenamedAndDeleted)
{
	ConverterPickerTester tester;
	const engine::ConverterPresets& presets = tester.receiver.ConverterPresets();
	for (const char* const name : {"First", "Second"})
		tester.receiver.ConverterPresets().Add({name, {Mixing::SdrPlusLo, name == std::string("First") ? 1e9 : 2e9}});
	tester.ClickKey();
	tester.ClickRow(7);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 2e9}));
	tester.Wait();
	tester.ClickRow(6);
	tester.ClickRow(6);
	tester.gui.Type("Renamed");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(presets.Own()[0].name, "Renamed");

	// Those that come with ImSDR stay as they are
	tester.Wait();
	tester.ClickRow(1);
	tester.ClickRow(1);
	tester.gui.Type("x");
	tester.gui.Key(ImGuiKey_Enter);
	CHECK_EQUAL(presets.All()[1].name, "Ham It Up");
	const float firstRow = ConverterPickerTester::kListTop + 11;
	CHECK_EQUAL(tester.gui.FindControls({200, firstRow}, {430, firstRow}).size(), 1u);

	// The converter in use stays, and can be saved again
	tester.ClickRow(6);
	tester.ClickCross(6);
	CHECK_EQUAL(presets.Own().size(), 1u);
	CHECK_EQUAL(presets.Own()[0].name, "Second");
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 1e9}));
	CHECK(tester.gui.ReadText().contains("Manual unsaved"));
	CHECK(tester.gui.CanUse(tester.SaveButton(8)));
	// This row has no name that could change, and nothing to delete
	const float manualRow = ConverterPickerTester::kListTop + 22 * 7.5f;
	CHECK_EQUAL(tester.gui.FindControls({200, manualRow}, {430, manualRow}).size(), 1u);
}

TEST(ConverterListMarksTheOneInUse)
{
	ConverterPickerTester tester;
	tester.receiver.ConverterPresets().Add({"Own", {Mixing::SdrPlusLo, 1e9}});
	tester.ClickKey();
	const ImRect list(0, ConverterPickerTester::kListTop, 1000, 700);
	const std::pair<dsp::Converter, int> expected[] = {{{}, 0}, {{Mixing::SdrPlusLo, 9750e6}, 4},
		{{Mixing::SdrPlusLo, 1e9}, 6}, {{Mixing::SdrPlusLo, 2e9}, 7}};
	for (const auto& [converter, row] : expected)
	{
		tester.receiver.SetConverter(converter);
		tester.gui.Frame();
		CHECK_EQUAL(test::ImGuiTester::MarkedRow(list, 22), row);
	}
}

TEST(ConverterKeyHasADotWhileOneIsInUse)
{
	ConverterPickerTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	// While the key is raised, only the dot has the accent colour
	const auto accentInKey = [&tester, &colors]
	{
		tester.gui.Frame();
		return test::ImGuiTester::Extent(colors.accentText, ImRect(8, 8, 40, 40));
	};
	CHECK(accentInKey().GetWidth() < 0);
	tester.receiver.SetConverter({Mixing::SdrPlusLo, 9750e6});
	CHECK(accentInKey().GetWidth() > 2);
	// A file doesn't use it
	tester.receiver.SelectSource(kPlayer);
	CHECK(accentInKey().GetWidth() < 0);
	tester.receiver.SelectSource(kSdr);
	CHECK(accentInKey().GetWidth() > 2);

	// Only the open popover makes the key look pressed, and colours its icon, above which the dot lies
	const ImVec2 face(14, 25);
	CHECK_EQUAL(test::ImGuiTester::ColorAt(face), colors.keyFace);
	tester.ClickKey();
	CHECK_EQUAL(test::ImGuiTester::ColorAt(face), colors.keyFaceOn);
	const float dotTop = accentInKey().Min.y;
	tester.receiver.SetConverter({});
	CHECK(dotTop < accentInKey().Min.y - 1);
}

TEST(ConverterKeyIsOffWithAFile)
{
	ConverterPickerTester tester;
	tester.receiver.SelectSource(kPlayer);
	tester.ClickKey();
	CHECK(!tester.IsOpen());
	tester.receiver.SelectSource(kSdr);
	tester.ClickKey();
	CHECK(tester.IsOpen());
}

// The popover still opens, and says why
TEST(ConverterIsGreyedOutWhileTheSdrIsLocked)
{
	ConverterPickerTester tester;
	dynamic_cast<test::FakeSource&>(tester.receiver.Source()).status.state = modules::SourceState::Running;
	tester.ClickKey();
	CHECK(!tester.gui.ReadText().contains("Locked"));
	tester.receiver.Recorder().SetRecording(true);
	CHECK(tester.gui.ReadText().contains("Locked while Baseband records"));
	tester.ClickRow(4);
	tester.EnterLo("1278.5", 6);
	tester.ClickMixing(1, 6);
	CHECK(tester.receiver.Converter() == dsp::Converter());
	// Not even a look of one that can be clicked
	const float row = ConverterPickerTester::kListTop + 11;
	CHECK(!tester.gui.CanUse({200, row}));
	const ImVec2 lo(150, ConverterPickerTester::kListTop + 22 * 6 + 45);
	tester.gui.Click(lo);
	CHECK_EQUAL(ImGui::GetActiveID(), 0u);
	CHECK(tester.gui.FindControls({90, row + 22 * 6 + 65}, {320, row + 22 * 6 + 65}).empty());

	tester.receiver.Recorder().SetRecording(false);
	tester.gui.Click(lo);
	CHECK(ImGui::GetActiveID() != 0);
	tester.gui.Key(ImGuiKey_Escape);
	tester.ClickRow(4);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 9750e6}));

	// Nor can one be saved
	tester.receiver.SetConverter({Mixing::SdrPlusLo, 5e9});
	CHECK(tester.gui.CanUse(tester.SaveButton(7)));
	tester.receiver.Recorder().SetRecording(true);
	tester.gui.Frame();
	const float listBottom = ConverterPickerTester::kListTop + 22 * 7 + 5;
	CHECK(tester.gui.FindControls({360, listBottom}, {360, 500}).empty());
}
