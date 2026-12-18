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
		gui.Click({125 + 67 * static_cast<float>(key), kListTop + 22 * static_cast<float>(rowCount) + 76});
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
		{Mixing::SdrPlusLo, 9750e6}, {Mixing::SdrPlusLo, 10'600e6}};
	for (const int row : {1, 2, 3, 4, 0})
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
	tester.EnterLo("1278.5", 5);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 1278.5e6}));
	// The list has another row now
	tester.ClickMixing(2, 6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::LoMinusSdr, 1278.5e6}));
	tester.ClickMixing(1, 6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrMinusLo, 1278.5e6}));
	tester.ClickRow(5);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrMinusLo, 1278.5e6}));

	// Back to one that the list knows, and the row is gone
	tester.EnterLo("125", 6);
	tester.ClickMixing(0, 5);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 125e6}));
	tester.EnterLo("-1", 6);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 0}));
	CHECK_EQUAL(tester.receiver.TunerFrequency(), 100e6);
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
	tester.ClickRow(3);
	tester.EnterLo("1278.5", 5);
	tester.ClickMixing(1, 5);
	CHECK(tester.receiver.Converter() == dsp::Converter());
	// Not even a look of one that can be clicked
	const float row = ConverterPickerTester::kListTop + 11;
	CHECK(!tester.gui.CanUse({200, row}));
	const ImVec2 lo(150, ConverterPickerTester::kListTop + 22 * 5 + 45);
	tester.gui.Click(lo);
	CHECK_EQUAL(ImGui::GetActiveID(), 0u);
	CHECK(tester.gui.FindControls({90, row + 22 * 5 + 65}, {320, row + 22 * 5 + 65}).empty());

	tester.receiver.Recorder().SetRecording(false);
	tester.gui.Click(lo);
	CHECK(ImGui::GetActiveID() != 0);
	tester.gui.Key(ImGuiKey_Escape);
	tester.ClickRow(3);
	CHECK(tester.receiver.Converter() == (dsp::Converter{Mixing::SdrPlusLo, 9750e6}));
}
