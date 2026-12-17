// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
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
	return panels;
}

struct SidebarTester
{
	void ClickCog() { gui.Click({kLeft + ui::Sidebar::Width() - 16, kTop + 15}); }

	static constexpr float kLeft = 10;
	static constexpr float kTop = 50;

	std::set<test::FakeSource*> fakes;
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	const modules::PanelRegistry panels = MakeSidebarPanels();
	engine::Receiver receiver{registry, {}, kFirst};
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
