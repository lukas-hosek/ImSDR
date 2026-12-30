// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioModule.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "ui/StatusBar.hpp"

#include <imgui_bevel/Style.hpp>
#include <imgui_bevel/ThemeRegistry.hpp>
#include <optional>
#include <set>
#include <string>

static const engine::SourceId kStatusBarSdr = {"fake", "1"};
constexpr float kStatusBarTop = 650;

static modules::ModuleRegistry MakeStatusBarModules(std::set<test::FakeSource*>& fakes)
{
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	registry.Add(modules::RadioModule::Type());
	return registry;
}

struct StatusBarTester
{
	// It applies its theme to ImGui, so after the tester has made the context
	StatusBarTester() { bar.emplace(); }

	test::FakeSource& Fake() { return **fakes.begin(); }
	static ImRect Amber()
	{
		return test::ImGuiTester::Extent(bevel::GetStyle().colors.warn, ImRect(0, kStatusBarTop, 1000, 700));
	}
	static bool IsEmpty(const ImRect& extent) { return extent.Min.x > extent.Max.x; }
	bool IsTooltipShown(ImVec2 mouse)
	{
		gui.MoveTo(mouse);
		return gui.ReadText().find("MODULE BUFFER DROPPED") != std::string::npos;
	}
	static float Middle() { return kStatusBarTop + ui::StatusBar::Height() / 2; }

	std::set<test::FakeSource*> fakes;
	const modules::ModuleRegistry registry = MakeStatusBarModules(fakes);
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kStatusBarSdr};
	dsp::QueueHealth spectrum{.fill = 0.35f, .gaps = 14};
	std::string error;
	std::optional<ui::StatusBar> bar;
	test::ImGuiTester gui{[this]
	{
		receiver.Update();
		if (bar)
			bar->Render({0, kStatusBarTop}, 1000, receiver, spectrum, error, ImRect(8, 8, 992, 640));
	}};
};

TEST(StatusBarTurnsAmberWhenSamplesAreLost)
{
	StatusBarTester tester;
	tester.gui.Frame();
	CHECK(StatusBarTester::IsEmpty(StatusBarTester::Amber()));

	// The HackRF's own gaps count for the source
	tester.Fake().status.hardwareGaps = 2;
	tester.Fake().status.longestHardwareGap = 0.0016;
	tester.gui.Frame();
	const ImRect amber = StatusBarTester::Amber();
	CHECK(!StatusBarTester::IsEmpty(amber));
	CHECK(amber.GetWidth() > 100);

	// Both readouts open the tooltip, which tells where
	const float middle = StatusBarTester::Middle();
	CHECK(tester.IsTooltipShown({amber.Min.x + 3, middle}));
	CHECK(tester.IsTooltipShown({amber.Max.x - 3, middle}));
	const std::string text = tester.gui.ReadText();
	CHECK(text.find("Fake 0 % 2 gaps, longest 1.6 ms") != std::string::npos);
	CHECK(text.find("Spectrum 35 % 14 skipped") != std::string::npos);
	// But nothing else
	CHECK(!tester.IsTooltipShown({amber.Min.x - 30, middle}));
	CHECK(!tester.IsTooltipShown({amber.Max.x + 30, middle}));
	CHECK(!tester.IsTooltipShown({amber.Min.x + 3, 300}));
}

TEST(StatusBarStaysInPlaceWhileTheBufferFills)
{
	StatusBarTester tester;
	// Amber, to find the readouts
	tester.Fake().health = {.fill = 0.09f, .gaps = 1};
	CHECK(tester.gui.ReadText().contains("  9 %"));
	const ImRect amber = StatusBarTester::Amber();
	CHECK(!StatusBarTester::IsEmpty(amber));

	tester.Fake().health.fill = 0.1f;
	CHECK(tester.gui.ReadText().contains("10 %"));
	CHECK_EQUAL(StatusBarTester::Amber().Max.x, amber.Max.x);
}

TEST(StatusBarTooltipHasARowPerModule)
{
	StatusBarTester tester;
	tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.Fake().health = {.fill = 0.5f, .gaps = 1, .longestGap = 0.21};
	tester.gui.Frame();
	const ImRect amber = StatusBarTester::Amber();
	CHECK(tester.IsTooltipShown({amber.Min.x + 3, StatusBarTester::Middle()}));
	const std::string text = tester.gui.ReadText();
	CHECK(text.contains("Fake 50 % 1 gap, 210 ms\nRadio 1 0 % 0\nRadio 2 0 % 0\nBaseband 0 % 0\nSpectrum"));
}

TEST(StatusBarShowsErrorsInPlaceOfTheDevice)
{
	StatusBarTester tester;
	tester.Fake().status.device = "Fake device";
	CHECK(tester.gui.ReadText().contains("Fake device"));

	tester.Fake().status.error = "The metadata file is damaged";
	std::string text = tester.gui.ReadText();
	CHECK(text.contains("The metadata file is damaged"));
	CHECK(!text.contains("Fake device"));

	// The app's own come first
	tester.error = "The session can't be read";
	text = tester.gui.ReadText();
	CHECK(text.contains("The session can't be read"));
	CHECK(!text.contains("The metadata file is damaged"));

	tester.error.clear();
	tester.Fake().status.error = {};
	CHECK(tester.gui.ReadText().contains("Fake device"));
}

TEST(StatusBarTakesItsThemeByName)
{
	StatusBarTester tester;
	CHECK_EQUAL(tester.bar->ThemeName(), "Navy");
	tester.bar->SetTheme("Daylight");
	CHECK_EQUAL(tester.bar->ThemeName(), "Daylight");
	CHECK(bevel::GetStyle().isLight);
	// Such as one that only a newer version has
	tester.bar->SetTheme("Ultraviolet");
	CHECK_EQUAL(tester.bar->ThemeName(), "Daylight");
	tester.bar->SetTheme("hax0r");
	CHECK_EQUAL(tester.bar->ThemeName(), "hax0r");
	CHECK(!bevel::GetStyle().isLight);
}

TEST(DarkThemesComeFirst)
{
	std::string names;
	for (const bevel::Theme& theme : bevel::Themes())
		names += theme.name + (theme.isLight ? " (light) " : " ");
	CHECK_EQUAL(names, "Navy Crimson hax0r Frost (light) Bone (light) Daylight (light) ");
}
