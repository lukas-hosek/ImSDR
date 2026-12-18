// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioPanel.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "ui/Sidebar.hpp"

static const engine::SourceId kFirst = {"fake", "1"};
static const engine::SourceId kSecond = {"fake", "2"};
static const engine::SourceId kWithoutPanel = {std::string(modules::PlayerSource::kTypeId), ""};

class FakePanel final : public modules::IModulePanel
{
public:
	explicit FakePanel(test::FakeSource& source) : _source(source) {}

	std::string Title() const override { return "FAKE " + _source.deviceId; }
	std::string Summary() const override { return "summary " + _source.deviceId; }
	void DrawBody() override { ImGui::TextUnformatted(("body " + _source.deviceId).c_str()); }
	bool HasSettings() const override { return true; }
	void DrawSettings() override { ImGui::TextUnformatted(("settings " + _source.deviceId).c_str()); }

private:
	test::FakeSource& _source;
};

static modules::PanelRegistry MakeSidebarPanels()
{
	modules::PanelRegistry panels;
	panels.Add("fake", [](modules::IModule& module) -> std::unique_ptr<modules::IModulePanel>
	{
		return std::make_unique<FakePanel>(dynamic_cast<test::FakeSource&>(module));
	});
	panels.Add(modules::RadioModule::kTypeId, [](modules::IModule& module) -> std::unique_ptr<modules::IModulePanel>
	{
		return std::make_unique<modules::RadioPanel>(static_cast<modules::RadioModule&>(module));
	});
	return panels;
}

static modules::ModuleRegistry MakeSidebarModules(std::set<test::FakeSource*>& fakes)
{
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	registry.Add(modules::RadioModule::Type());
	return registry;
}

struct SidebarTester
{
	void ClickCog() { gui.Click({kLeft + ui::Sidebar::Width() - 16, kTop + 15}); }

	static constexpr float kLeft = 10;
	static constexpr float kTop = 50;

	std::set<test::FakeSource*> fakes;
	const modules::ModuleRegistry registry = MakeSidebarModules(fakes);
	const modules::PanelRegistry panels = MakeSidebarPanels();
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kFirst};
	ui::Sidebar sidebar{panels, receiver};
	test::ImGuiTester gui{[this]
	{
		receiver.Update();
		ImGui::SetCursorPos({kLeft, kTop});
		sidebar.Render(600, ImRect(400, kTop, 990, 650));
	}};
};

TEST(SidebarShowsTheActiveSource)
{
	SidebarTester tester;
	CHECK(tester.gui.ReadText().contains("body 1"));
	tester.receiver.SelectSource(kSecond);
	CHECK(tester.gui.ReadText().contains("body 2"));
	CHECK(!tester.gui.ReadText().contains("body 1"));

	// Not every source has to have settings
	tester.receiver.SelectSource(kWithoutPanel);
	CHECK(!tester.gui.ReadText().contains("body"));
	tester.receiver.SelectSource(kFirst);
	CHECK(tester.gui.ReadText().contains("body 1"));
}

TEST(SidebarOpensTheSettingsOfTheSource)
{
	SidebarTester tester;
	CHECK(!tester.gui.ReadText().contains("settings 1"));
	tester.ClickCog();
	CHECK(tester.gui.ReadText().contains("settings 1"));
	// They belong to a source that is gone
	tester.receiver.SelectSource(kSecond);
	tester.gui.Frame();
	CHECK(!tester.gui.ReadText().contains("settings"));
	CHECK(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
	tester.ClickCog();
	CHECK(tester.gui.ReadText().contains("settings 2"));
	tester.gui.Key(ImGuiKey_Escape);
	CHECK(!tester.gui.ReadText().contains("settings"));
	CHECK(tester.gui.ReadText().contains("body 2"));
}

TEST(SidebarShowsTheRadiosBelowTheSource)
{
	SidebarTester tester;
	engine::Receiver& receiver = tester.receiver;
	CHECK(!tester.gui.ReadText().contains("Volume"));
	receiver.AddDemodulator(modules::RadioModule::kTypeId);
	modules::IDemodulator* const second = receiver.AddDemodulator(modules::RadioModule::kTypeId);
	const auto countWindows = [&tester]
	{
		const std::string text = tester.gui.ReadText();
		int count = 0;
		for (size_t i = text.find("Volume"); i != std::string::npos; i = text.find("Volume", i + 1))
			++count;
		CHECK(text.find("body") < text.find("Volume"));
		return count;
	};
	CHECK_EQUAL(countWindows(), 2);
	// Another source changes nothing about them
	receiver.SelectSource(kSecond);
	CHECK_EQUAL(countWindows(), 2);
	receiver.RemoveDemodulator(*second);
	CHECK_EQUAL(countWindows(), 1);
}

TEST(SidebarSelectsByTheHeaders)
{
	SidebarTester tester;
	engine::Receiver& receiver = tester.receiver;
	modules::IDemodulator* const radio = receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.gui.Frame();
	// The middle of the source's header, away from its chevron and cog
	const ImVec2 sourceHeader(SidebarTester::kLeft + 120, SidebarTester::kTop + 15);
	tester.gui.Click(sourceHeader);
	CHECK(receiver.IsSelected(receiver.Source()));
	CHECK(receiver.SelectedDemodulator() == nullptr);
	// Its body doesn't
	tester.gui.Click({sourceHeader.x, sourceHeader.y + 30});
	CHECK(receiver.IsSelected(receiver.Source()));
	// The radio's header lies below the source's window
	const std::vector<ImVec2> headers = tester.gui.FindControls(
		{sourceHeader.x, sourceHeader.y + 30}, {sourceHeader.x, sourceHeader.y + 300});
	bool isFound = false;
	for (const ImVec2 control : headers)
	{
		tester.gui.Click(control);
		if (receiver.IsSelected(*radio))
		{
			isFound = true;
			break;
		}
	}
	CHECK(isFound);
	// The cog opens the settings, and selects nothing
	tester.ClickCog();
	CHECK(tester.gui.ReadText().contains("settings 1"));
	CHECK(receiver.IsSelected(*radio));
}
