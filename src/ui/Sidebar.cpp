// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/Sidebar.hpp"

#include "ui/Drawing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>
#include <string>
#include <utility>

namespace ui
{

// At 1x scale
constexpr float kDefaultWidth = SidebarState().width;
// The radio's mode keys need it
constexpr float kMinWidth = 300.0f;
constexpr float kMaxWidth = 600.0f;
constexpr float kAddListWidth = 230.0f;
constexpr float kAddRowHeight = 22.0f;

Sidebar::Sidebar(const modules::ModuleRegistry& registry, const modules::PanelRegistry& panels,
	modules::IPanelHost& host, engine::Receiver& receiver)
	: _registry(registry), _panels(panels), _host(host), _receiver(receiver),
	  _recorderWindow(MakeWindow(receiver.Recorder())), _width(kDefaultWidth),
	  _addKey("add", {{.label = {}, .icon = bevel::icons::DrawPlus}}),
	  _railAddKey("add", {{.label = {}, .icon = bevel::icons::DrawPlus}}), _addList("add list", kAddListWidth)
{
	_railWindowKeys.SetVertical(true);
	_railAddKey.SetVertical(true);
	_railRecorderKey.SetVertical(true);
}

float Sidebar::Width() const
{
	const float column = _isFolded ? bevel::Rail::Width() : std::round(_width * bevel::DpiScale());
	return column + bevel::Splitter::Thickness();
}

SidebarState Sidebar::GetState() const
{
	SidebarState state = {
		.width = _width,
		.isFolded = _isFolded,
		.isSourceOpen = _sourceWindow == nullptr || _sourceWindow->IsOpen(),
		.isRecorderOpen = _recorderWindow == nullptr || _recorderWindow->IsOpen(),
	};
	for (const std::unique_ptr<ModuleWindow>& window : _demodulatorWindows)
		state.areDemodulatorsOpen.push_back(window->IsOpen());
	return state;
}

void Sidebar::SetState(const SidebarState& state)
{
	_width = std::clamp(state.width, kMinWidth, kMaxWidth);
	_isFolded = state.isFolded;
	// The windows of modules that were added just now
	FollowModules();
	if (_sourceWindow != nullptr)
		_sourceWindow->SetOpen(state.isSourceOpen);
	const size_t count = std::min(_demodulatorWindows.size(), state.areDemodulatorsOpen.size());
	for (size_t index = 0; index < count; ++index)
		_demodulatorWindows[index]->SetOpen(state.areDemodulatorsOpen[index]);
	if (_recorderWindow != nullptr)
		_recorderWindow->SetOpen(state.isRecorderOpen);
}

std::unique_ptr<ModuleWindow> Sidebar::MakeWindow(modules::IModule& module, int number) const
{
	std::unique_ptr<modules::IModulePanel> panel = _panels.Create(module, _host);
	return panel != nullptr ? std::make_unique<ModuleWindow>(module, std::move(panel), number) : nullptr;
}

void Sidebar::FollowModules()
{
	modules::IIqSource& source = _receiver.Source();
	if (_sourceWindow == nullptr || !_sourceWindow->BelongsTo(source))
		_sourceWindow = MakeWindow(source);

	std::vector<std::unique_ptr<ModuleWindow>> previous = std::exchange(_demodulatorWindows, {});
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _receiver.Demodulators())
	{
		const auto existing = std::ranges::find_if(previous, [&demodulator](const std::unique_ptr<ModuleWindow>& window)
		{
			return window != nullptr && window->BelongsTo(*demodulator);
		});
		if (existing != previous.end())
			_demodulatorWindows.push_back(std::move(*existing));
		else if (std::unique_ptr<ModuleWindow> window = MakeWindow(*demodulator, demodulator->Number()))
		{
			_demodulatorWindows.push_back(std::move(window));
			_addedWindow = _demodulatorWindows.back().get();
		}
	}
	// It may be gone
	const std::vector<ModuleWindow*> windows = UpperWindows();
	if (_flownOutWindow != _recorderWindow.get() && std::ranges::find(windows, _flownOutWindow) == windows.end())
		_flownOutWindow = nullptr;
}

std::vector<ModuleWindow*> Sidebar::UpperWindows() const
{
	std::vector<ModuleWindow*> windows;
	if (_sourceWindow != nullptr)
		windows.push_back(_sourceWindow.get());
	for (const std::unique_ptr<ModuleWindow>& window : _demodulatorWindows)
		windows.push_back(window.get());
	return windows;
}

void Sidebar::Render(float height, const ImRect& popoverArea)
{
	RemoveClicked();
	FollowModules();
	if (_isFolded)
		RenderRail(height, popoverArea);
	else
		RenderColumn(height, popoverArea);
}

ModuleWindowClicks Sidebar::RenderWindow(ModuleWindow& window, const ImRect& popoverArea)
{
	const ModuleWindowClicks clicks = window.Render(popoverArea, _receiver.IsSelected(window.Module()));
	if (clicks.isHeaderClicked)
		_receiver.Select(window.Module());
	return clicks;
}

void Sidebar::RenderColumn(float height, const ImRect& popoverArea)
{
	const float scale = bevel::DpiScale();
	float width = std::round(_width * scale);
	if (_column.Begin("RECEIVER", ImVec2(width, height), _isFolded))
	{
		if (_sourceWindow != nullptr)
			RenderWindow(*_sourceWindow, popoverArea);
		if (_column.Section("DEMODULATORS", _addKey, _addList.IsOpen() ? 1u : 0u) == 0)
			_addList.Open();
		RenderAddList(popoverArea, _addKey.KeyRect(0).GetCenter());
		for (const std::unique_ptr<ModuleWindow>& window : _demodulatorWindows)
		{
			if (RenderWindow(*window, popoverArea).isRemoveClicked)
				_removedWindow = window.get();
			// It may lie below the end of a full column
			if (window.get() == _addedWindow)
			{
				ImGui::SetScrollHereY(1.0f);
				_addedWindow = nullptr;
			}
		}
		if (_recorderWindow != nullptr)
		{
			_column.AlignRestToBottom();
			RenderWindow(*_recorderWindow, popoverArea);
		}
	}
	_column.End();
	ImGui::SameLine(0.0f, 0.0f);
	if (_splitter.Render(width, std::round(kMinWidth * scale), std::round(kMaxWidth * scale),
			std::round(kDefaultWidth * scale), height))
		_width = width / scale;
}

void Sidebar::RenderRail(float height, const ImRect& popoverArea)
{
	// Unfolded later, the column shouldn't jump to it
	_addedWindow = nullptr;
	ImGui::PushFont(nullptr, kToolbarFontSize);
	_rail.Begin(height, _isFolded);
	RenderRailKeys(_railWindowKeys, UpperWindows(), false, popoverArea);
	if (_rail.Keys(_railAddKey, _addList.IsOpen() ? 1u : 0u) == 0)
		_addList.Open();
	RenderAddList(popoverArea, _railAddKey.KeyRect(0).GetCenter());
	if (_recorderWindow != nullptr)
		RenderRailKeys(_railRecorderKey, std::array{_recorderWindow.get()}, true, popoverArea);
	_rail.End();
	ImGui::PopFont();
}

void Sidebar::RenderRailKeys(bevel::KeyGroup& keys, std::span<ModuleWindow* const> windows, bool isAtBottom,
	const ImRect& popoverArea)
{
	std::vector<bevel::KeySpec> specs;
	uint32_t onMask = 0;
	for (size_t index = 0; index < windows.size(); ++index)
	{
		specs.push_back(windows[index]->RailKey());
		if (windows[index] == _flownOutWindow)
			onMask |= 1u << index;
	}
	keys.SetKeys(std::move(specs));

	const int clicked = isAtBottom ? _rail.KeysAtBottom(keys, onMask) : _rail.Keys(keys, onMask);
	if (const int hovered = keys.HoveredKey(); hovered >= 0)
		bevel::Tooltip(windows[static_cast<size_t>(hovered)]->Title().c_str());
	if (clicked >= 0)
	{
		_flownOutWindow = windows[static_cast<size_t>(clicked)];
		_receiver.Select(_flownOutWindow->Module());
		_flownOutWindow->OpenFlyout();
	}
	const auto flownOut = std::ranges::find(windows, _flownOutWindow);
	if (flownOut == windows.end())
		return;
	const size_t index = static_cast<size_t>(flownOut - windows.begin());
	// As wide as in the column
	if (!_flownOutWindow->RenderFlyout(popoverArea, keys.KeyRect(index).GetCenter(), _width,
			_receiver.IsSelected(_flownOutWindow->Module())))
		_flownOutWindow = nullptr;
}

void Sidebar::RenderAddList(const ImRect& area, ImVec2 anchor)
{
	if (!_addList.Begin(area, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom))
		return;
	const bevel::Style& style = bevel::GetStyle();
	for (const modules::DemodulatorType& type : _registry.Demodulators())
	{
		const bevel::PopoverRow row =
			bevel::Popover::ListRow(std::string(type.typeId).c_str(), Scaled(kAddRowHeight), false);
		ImGui::PushFont(nullptr, style.fonts.smallSize);
		DrawCell(row.rect, row.rect.Min.x, style.colors.text, type.name);
		ImGui::PopFont();
		ImGui::PushFont(nullptr, style.fonts.captionSize);
		DrawCell(row.rect, row.rect.Max.x - TextWidth(type.hint), style.colors.mutedText, type.hint);
		ImGui::PopFont();
		if (row.isClicked)
		{
			_receiver.AddDemodulator(type.typeId);
			ImGui::CloseCurrentPopup();
		}
	}
	_addList.End();
}

void Sidebar::RemoveClicked()
{
	const auto window = std::ranges::find(_demodulatorWindows, std::exchange(_removedWindow, nullptr),
		&std::unique_ptr<ModuleWindow>::get);
	if (window == _demodulatorWindows.end())
		return;
	const modules::IModule* const module = &(*window)->Module();
	// The window goes first, as it refers to the module
	_demodulatorWindows.erase(window);
	const std::span<const std::unique_ptr<modules::IDemodulator>> demodulators = _receiver.Demodulators();
	const auto found = std::ranges::find_if(demodulators, [module](const std::unique_ptr<modules::IDemodulator>& each)
	{
		return each.get() == module;
	});
	if (found != demodulators.end())
		_receiver.RemoveDemodulator(**found);
}

} // namespace ui
