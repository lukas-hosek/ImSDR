// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerSource.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/ConverterPicker.hpp"

using Mixing = dsp::Converter::Mixing;

static const engine::SourceId kSdr = {"fake", "1"};
static const engine::SourceId kPlayer = {std::string(modules::PlayerSource::kTypeId), ""};

static modules::ModuleRegistry MakeRegistry(std::set<test::FakeSource*>& fakes)
{
	modules::ModuleRegistry registry;
	registry.Add(std::make_unique<test::FakeProvider>(fakes));
	registry.Add(std::make_unique<modules::PlayerProvider>());
	return registry;
}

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
	modules::ModuleRegistry registry = MakeRegistry(fakes);
	engine::Receiver receiver{registry, {}, kSdr};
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
