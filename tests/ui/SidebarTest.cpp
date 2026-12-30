// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptPanel.hpp"
#include "modules/demods/radio/RadioPanel.hpp"
#include "modules/recorder/BasebandPanel.hpp"
#include "support/FakePanelHost.hpp"
#include "support/FakeSource.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"
#include "ui/Sidebar.hpp"

#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Rail.hpp>
#include <imgui_bevel/Splitter.hpp>
#include <stdexcept>
#include <string_view>

static const engine::SourceId kFirst = {"fake", "1"};
static const engine::SourceId kSecond = {"fake", "2"};
static const engine::SourceId kWithoutPanel = {std::string(modules::PlayerSource::kTypeId), ""};

class FakePanel final : public modules::IModulePanel
{
public:
	explicit FakePanel(test::FakeSource& source) : _source(source) {}

	std::string Title() const override { return "FAKE " + _source.deviceId; }
	std::string Summary() const override { return "summary " + _source.deviceId; }
	bevel::IconPainter RailIcon() const override { return bevel::icons::DrawCog; }
	void DrawBody() override { ImGui::TextUnformatted(("body " + _source.deviceId).c_str()); }
	bool HasSettings() const override { return true; }
	void DrawSettings() override { ImGui::TextUnformatted(("settings " + _source.deviceId).c_str()); }

private:
	test::FakeSource& _source;
};

static modules::PanelRegistry MakeSidebarPanels()
{
	using Panel = std::unique_ptr<modules::IModulePanel>;
	modules::PanelRegistry panels;
	panels.Add("fake", [](modules::IModule& module, modules::IPanelHost&) -> Panel
	{
		return std::make_unique<FakePanel>(dynamic_cast<test::FakeSource&>(module));
	});
	panels.Add(modules::RadioModule::kTypeId, [](modules::IModule& module, modules::IPanelHost& host) -> Panel
	{
		return std::make_unique<modules::RadioPanel>(static_cast<modules::RadioModule&>(module), host);
	});
	panels.Add(modules::MetopAhrptModule::kTypeId, [](modules::IModule& module, modules::IPanelHost& host) -> Panel
	{
		return std::make_unique<modules::MetopAhrptPanel>(static_cast<modules::MetopAhrptModule&>(module), host);
	});
	return panels;
}

static modules::ModuleRegistry MakeSidebarModules(std::set<test::FakeSource*>& fakes)
{
	modules::ModuleRegistry registry = test::MakeSources(fakes);
	registry.Add(modules::RadioModule::Type());
	registry.Add(modules::MetopAhrptModule::Type());
	return registry;
}

static modules::PanelRegistry MakeSidebarPanelsWithRecorder()
{
	modules::PanelRegistry panels = MakeSidebarPanels();
	modules::RegisterBasebandRecorder(panels);
	return panels;
}

struct SidebarTester
{
	explicit SidebarTester(modules::PanelRegistry panels = MakeSidebarPanels()) : panels(std::move(panels)) {}

	void ClickCog() { gui.Click({kLeft + kColumnWidth - 16, kSourceHeaderY}); }
	// Down the right edge of the column, where the keys of the headings are, with the controls of open windows
	std::vector<ImVec2> RightKeys()
	{
		const float x = kLeft + kColumnWidth - 18;
		return gui.FindControls({x, kTop}, {x, kTop + height});
	}
	// Of the list that a key opened
	std::vector<ImVec2> Rows(ImVec2 key) { return gui.FindControls({500, key.y - 40}, {500, key.y + 60}); }
	ImVec2 FirstRow(ImVec2 key)
	{
		const std::vector<ImVec2> rows = Rows(key);
		return rows.empty() ? ImVec2() : rows.front();
	}
	ImGuiWindow& Column() const
	{
		for (ImGuiWindow* const window : ImGui::GetCurrentContext()->Windows)
		{
			if (std::string_view(window->Name).starts_with("test/column_"))
				return *window;
		}
		throw std::runtime_error("no column");
	}

	static constexpr float kLeft = 10;
	static constexpr float kTop = 50;
	static constexpr float kColumnWidth = 330;
	// Under the column's heading
	static constexpr float kSourceHeaderY = kTop + 24 + 8 + 15;

	std::set<test::FakeSource*> fakes;
	const modules::ModuleRegistry registry = MakeSidebarModules(fakes);
	const modules::PanelRegistry panels;
	test::TestContext app;
	engine::Receiver receiver{registry, app.context, kFirst};
	float height = 600;
	test::FakePanelHost host;
	ui::Sidebar sidebar{registry, panels, host, receiver};
	test::ImGuiTester gui{[this]
	{
		receiver.Update();
		ImGui::SetCursorPos({kLeft, kTop});
		sidebar.Render(height, ImRect(400, kTop, 990, 650));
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
	const ImVec2 sourceHeader(SidebarTester::kLeft + 120, SidebarTester::kSourceHeaderY);
	tester.gui.Click(sourceHeader);
	CHECK(receiver.IsSelected(receiver.Source()));
	// The radio's header lies below the source's window: the first control that selects it
	const std::vector<ImVec2> controls = tester.gui.FindControls(
		{sourceHeader.x, sourceHeader.y + 30}, {sourceHeader.x, sourceHeader.y + 300});
	size_t selecting = controls.size();
	for (size_t index = 0; index < controls.size() && selecting == controls.size(); ++index)
	{
		tester.gui.Click(controls[index]);
		if (receiver.IsSelected(*radio))
			selecting = index;
	}
	CHECK(selecting < controls.size());
	// Nothing in the radio's window below it selects, nor the source's body
	for (size_t index = selecting + 1; index < controls.size(); ++index)
	{
		receiver.Select(receiver.Source());
		tester.gui.Click(controls[index]);
		CHECK(!receiver.IsSelected(*radio));
		tester.gui.Key(ImGuiKey_Escape);
	}
	tester.gui.Click({sourceHeader.x, sourceHeader.y + 40});
	CHECK(receiver.IsSelected(receiver.Source()));
	receiver.Select(*radio);
	tester.gui.Click({sourceHeader.x, sourceHeader.y + 40});
	CHECK(receiver.IsSelected(*radio));
	// The cog opens the settings, and selects nothing
	tester.ClickCog();
	CHECK(tester.gui.ReadText().contains("settings 1"));
	CHECK(receiver.IsSelected(*radio));
}

TEST(SidebarAddsAndRemovesRadios)
{
	SidebarTester tester;
	engine::Receiver& receiver = tester.receiver;
	tester.gui.Frame();
	// The keys of the column's heading, of the source's window and of the heading over the demodulators
	std::vector<ImVec2> keys = tester.RightKeys();
	CHECK_EQUAL(keys.size(), 3u);
	if (keys.size() < 3)
		return;
	for (int count = 1; count <= 2; ++count)
	{
		tester.gui.Click(keys[2]);
		tester.gui.Click(tester.FirstRow(keys[2]));
		CHECK_EQUAL(receiver.Demodulators().size(), static_cast<size_t>(count));
		CHECK(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
	}
	CHECK(receiver.IsSelected(*receiver.Demodulators()[1]));
	CHECK_EQUAL(receiver.Demodulators()[1]->Number(), 2);

	// The cross in the header of the first radio's window
	keys = tester.RightKeys();
	CHECK(keys.size() > 4);
	tester.gui.Click(keys.at(3));
	CHECK_EQUAL(receiver.Demodulators().size(), 1u);
	CHECK_EQUAL(receiver.Demodulators()[0]->Number(), 2);
	const std::string text = tester.gui.ReadText();
	CHECK_EQUAL(text.find("Volume"), text.rfind("Volume"));
	// The source has none
	CHECK(text.contains("body 1"));
}

TEST(SidebarFoldsToARailThatFliesWindowsOut)
{
	SidebarTester tester;
	engine::Receiver& receiver = tester.receiver;
	receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.gui.Frame();
	const float columnWidth = tester.sidebar.Width();
	tester.gui.Click(tester.RightKeys().at(0));
	CHECK_EQUAL(tester.sidebar.Width(), bevel::Rail::Width() + bevel::Splitter::Thickness());
	std::string text = tester.gui.ReadText();
	CHECK(!text.contains("body 1"));
	CHECK(!text.contains("Volume"));

	// Down the rail: the key that unfolds it, one for each window, and the add key
	const float middle = SidebarTester::kLeft + bevel::Rail::Width() / 2;
	std::vector<ImVec2> keys =
		tester.gui.FindControls({middle, SidebarTester::kTop}, {middle, SidebarTester::kTop + 300});
	CHECK_EQUAL(keys.size(), 4u);
	if (keys.size() < 4)
		return;
	tester.gui.Click(keys[1]);
	text = tester.gui.ReadText();
	CHECK(text.contains("body 1"));
	CHECK(receiver.IsSelected(receiver.Source()));
	// Its cog opens the settings beside it, and it stays
	const std::vector<ImVec2> cogs = tester.gui.FindControls({713, keys[1].y - 40}, {713, keys[1].y + 40});
	CHECK(!cogs.empty());
	if (!cogs.empty())
		tester.gui.Click(cogs.front());
	text = tester.gui.ReadText();
	CHECK(text.contains("settings 1"));
	CHECK(text.contains("body 1"));
	tester.gui.Key(ImGuiKey_Escape);

	// The radio's key flies the radio out, and selects it
	tester.gui.Click(keys[2]);
	text = tester.gui.ReadText();
	CHECK(text.contains("Volume"));
	CHECK(!text.contains("body 1"));
	CHECK(receiver.IsSelected(*receiver.Demodulators()[0]));
	// A click outside closes it
	tester.gui.Click({800, 640});
	CHECK(!tester.gui.ReadText().contains("Volume"));

	// The add key adds a radio, which gets a key too
	tester.gui.Click(keys[3]);
	tester.gui.Click(tester.FirstRow(keys[3]));
	CHECK_EQUAL(receiver.Demodulators().size(), 2u);
	keys = tester.gui.FindControls({middle, SidebarTester::kTop}, {middle, SidebarTester::kTop + 300});
	CHECK_EQUAL(keys.size(), 5u);

	// Unfolded, it is as wide as before
	tester.gui.Click(keys.at(0));
	CHECK_EQUAL(tester.sidebar.Width(), columnWidth);
	CHECK(tester.gui.ReadText().contains("body 1"));
}

TEST(SidebarWidthIsSetWithTheSplitter)
{
	SidebarTester tester;
	const float splitter = SidebarTester::kLeft + SidebarTester::kColumnWidth + bevel::Splitter::Thickness() / 2;
	const float y = SidebarTester::kTop + 300;
	CHECK_EQUAL(tester.sidebar.Width(), SidebarTester::kColumnWidth + bevel::Splitter::Thickness());
	tester.gui.MoveTo({splitter, y});
	tester.gui.Press();
	tester.gui.MoveTo({splitter + 100, y});
	tester.gui.Release();
	CHECK_EQUAL(tester.sidebar.Width(), SidebarTester::kColumnWidth + 100 + bevel::Splitter::Thickness());
	// Between limits
	tester.gui.MoveTo({splitter + 100, y});
	tester.gui.Press();
	tester.gui.MoveTo({splitter + 600, y});
	CHECK_EQUAL(tester.sidebar.Width(), 600 + bevel::Splitter::Thickness());
	tester.gui.MoveTo({0, y});
	tester.gui.Release();
	CHECK_EQUAL(tester.sidebar.Width(), 300 + bevel::Splitter::Thickness());
}

TEST(SidebarShowsARadioThatIsAddedToAFullColumn)
{
	SidebarTester tester;
	tester.height = 300;
	tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.gui.Frame();
	tester.gui.Frame();
	CHECK_EQUAL(tester.Column().Scroll.y, 0.0f);
	tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.gui.Frame();
	tester.gui.Frame();
	CHECK(tester.Column().Scroll.y > 0);
	CHECK_EQUAL(tester.Column().Scroll.y, tester.Column().ScrollMax.y);
}

TEST(SidebarHasTheRecorderAtTheBottom)
{
	SidebarTester tester(MakeSidebarPanelsWithRecorder());
	engine::Receiver& receiver = tester.receiver;
	receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.gui.Frame();
	tester.gui.Frame();
	const std::string text = tester.gui.ReadText();
	CHECK(text.find("Volume") < text.find("BASEBAND"));
	// Its window has a thin shadow line, and nothing below it
	const float bottom = SidebarTester::kTop + tester.height;
	const float x = SidebarTester::kLeft + 120;
	const std::vector<ImVec2> rows = tester.gui.FindControls({x, bottom - 260}, {x, bottom});
	CHECK(!rows.empty());
	CHECK(bottom - rows.back().y < 30);

	// Its header selects it, and has REC but no key that removes it
	std::vector<ImVec2> headers;
	for (const ImVec2 row : rows)
	{
		tester.gui.Click(row);
		if (receiver.IsSelected(receiver.Recorder()))
			headers.push_back(row);
		receiver.Select(receiver.Source());
		tester.gui.Key(ImGuiKey_Escape);
	}
	CHECK_EQUAL(headers.size(), 1u);
	const float right = SidebarTester::kLeft + SidebarTester::kColumnWidth;
	const std::vector<ImVec2> keys = tester.gui.FindControls({x, headers.at(0).y}, {right, headers.at(0).y});
	CHECK_EQUAL(keys.size(), 2u); // the header itself and REC
	tester.gui.Click(keys.back());
	CHECK(receiver.Recorder().GetRecordingStatus().state == modules::RecordingStatus::State::Armed);
	CHECK(tester.gui.ReadText().contains("armed"));
	receiver.Recorder().SetRecording(false);
}

TEST(SidebarRailHasTheRecorderAtTheBottom)
{
	SidebarTester tester(MakeSidebarPanelsWithRecorder());
	tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.gui.Frame();
	tester.gui.Click(tester.RightKeys().at(0));
	const float middle = SidebarTester::kLeft + bevel::Rail::Width() / 2;
	const float bottom = SidebarTester::kTop + tester.height;
	const std::vector<ImVec2> keys = tester.gui.FindControls({middle, SidebarTester::kTop}, {middle, bottom});
	CHECK_EQUAL(keys.size(), 5u);
	CHECK(bottom - keys.back().y < 30);
	tester.gui.Click(keys.back());
	CHECK(tester.gui.ReadText().contains("Capture"));
	CHECK(tester.receiver.IsSelected(tester.receiver.Recorder()));
	// Another one takes its place
	tester.gui.Key(ImGuiKey_Escape);
	tester.gui.Click(keys.at(2));
	CHECK(!tester.gui.ReadText().contains("Capture"));
	CHECK(tester.gui.ReadText().contains("Volume"));
}

TEST(SidebarComesBackAsItWas)
{
	const ui::SidebarState state = {
		.width = 400,
		.isSourceOpen = false,
		.areDemodulatorsOpen = {false, true, false},
		.isRecorderOpen = false,
	};
	// Before the first frame, with the modules that were just added
	SidebarTester tester(MakeSidebarPanelsWithRecorder());
	for (int number = 1; number <= 3; ++number)
		tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.sidebar.SetState(state);
	tester.gui.Frame();
	tester.gui.Frame();
	const ui::SidebarState same = tester.sidebar.GetState();
	CHECK_EQUAL(same.width, 400);
	CHECK(!same.isFolded);
	CHECK(!same.isSourceOpen);
	CHECK(same.areDemodulatorsOpen == state.areDemodulatorsOpen);
	CHECK(!same.isRecorderOpen);
	const std::string text = tester.gui.ReadText();
	CHECK(!text.contains("body 1"));
	CHECK(!text.contains("Capture"));
	const size_t volume = text.find("Volume");
	CHECK(volume != std::string::npos);
	CHECK(text.find("Volume", volume + 1) == std::string::npos);

	tester.sidebar.SetState({.isFolded = true});
	CHECK(tester.sidebar.GetState().isFolded);
	CHECK_EQUAL(tester.sidebar.Width(), bevel::Rail::Width() + bevel::Splitter::Thickness());
}

// Only a demodulator that the user adds is scrolled into view
TEST(SidebarStartsAtItsTop)
{
	SidebarTester tester;
	for (int number = 1; number <= 8; ++number)
		tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	tester.sidebar.SetState({.areDemodulatorsOpen = std::vector<bool>(8, true)});
	for (int frame = 0; frame < 5; ++frame)
		tester.gui.Frame();
	CHECK(tester.Column().ScrollMax.y > 0);
	CHECK_EQUAL(tester.Column().Scroll.y, 0);
}

TEST(SidebarLimitsAStateFromAFile)
{
	SidebarTester tester;
	tester.receiver.AddDemodulator(modules::RadioModule::kTypeId);
	// More windows than there are
	tester.sidebar.SetState({.width = 1e30f, .areDemodulatorsOpen = {false, true, true}});
	CHECK_EQUAL(tester.sidebar.GetState().width, 600);
	CHECK((tester.sidebar.GetState().areDemodulatorsOpen == std::vector<bool>{false}));
	tester.sidebar.SetState({.width = -1});
	CHECK_EQUAL(tester.sidebar.GetState().width, 300);
}

TEST(SidebarRemovesADecoderWithItsWindowOpen)
{
	SidebarTester tester;
	engine::Receiver& receiver = tester.receiver;
	ImGui::GetIO().DisplaySize.y = 1000;
	tester.height = 900;
	receiver.AddDemodulator(modules::MetopAhrptModule::kTypeId);
	tester.gui.Frame();
	CHECK(tester.gui.ReadText().contains("Reed-Sol."));
	const std::vector<ImVec2> keys = tester.RightKeys();
	CHECK(keys.size() >= 4);
	if (keys.size() < 4)
		return;
	tester.gui.Click(keys[3]);
	tester.gui.Frame();
	CHECK(receiver.Demodulators().empty());
	CHECK(!tester.gui.ReadText().contains("Reed-Sol."));
	CHECK_EQUAL(tester.host.constellationsDestroyedTooEarly, 0);
}

TEST(SidebarOffersASatelliteDecoder)
{
	SidebarTester tester;
	engine::Receiver& receiver = tester.receiver;
	// Room for its whole window, without a scroll bar
	ImGui::GetIO().DisplaySize.y = 1000;
	tester.height = 900;
	tester.gui.Frame();
	const ImVec2 add = tester.RightKeys().at(2);
	tester.gui.Click(add);
	const std::vector<ImVec2> rows = tester.Rows(add);
	CHECK_EQUAL(rows.size(), 2u);
	if (rows.size() < 2)
		return;
	tester.gui.Click(rows[1]);
	CHECK_EQUAL(receiver.Demodulators().size(), 1u);
	const modules::IDemodulator* const decoder = receiver.SelectedDemodulator();
	CHECK(decoder != nullptr && decoder->TypeId() == modules::MetopAhrptModule::kTypeId);
	CHECK(tester.gui.ReadText().contains("Reed-Sol."));

	// Its key in the folded sidebar opens the window beside it
	tester.gui.Click(tester.RightKeys().at(0));
	CHECK(!tester.gui.ReadText().contains("Reed-Sol."));
	const float middle = SidebarTester::kLeft + bevel::Rail::Width() / 2;
	const std::vector<ImVec2> keys =
		tester.gui.FindControls({middle, SidebarTester::kTop}, {middle, SidebarTester::kTop + 300});
	CHECK_EQUAL(keys.size(), 4u);
	if (keys.size() < 4)
		return;
	tester.gui.Click(keys[2]);
	CHECK(tester.gui.ReadText().contains("Reed-Sol."));
}
