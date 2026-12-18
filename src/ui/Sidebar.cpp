// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/Sidebar.hpp"

#include "ui/Drawing.hpp"

#include <algorithm>
#include <cmath>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Style.hpp>
#include <string>
#include <utility>

namespace ui
{

// At 1x scale
constexpr float kDefaultWidth = 330.0f;
// The radio's mode keys need it
constexpr float kMinWidth = 300.0f;
constexpr float kMaxWidth = 600.0f;
constexpr float kAddListWidth = 230.0f;
constexpr float kAddRowHeight = 22.0f;

Sidebar::Sidebar(const modules::ModuleRegistry& registry, const modules::PanelRegistry& panels,
	modules::IPanelHost& host, engine::Receiver& receiver)
	: _registry(registry), _panels(panels), _host(host), _receiver(receiver), _width(kDefaultWidth),
	  _addKey("add", {{.label = {}, .icon = bevel::icons::DrawPlus}}),
	  _railAddKey("add", {{.label = {}, .icon = bevel::icons::DrawPlus}}), _addList("add list", kAddListWidth)
{
	_railWindowKeys.SetVertical(true);
	_railAddKey.SetVertical(true);
}

float Sidebar::Width() const
{
	const float column = _isFolded ? bevel::Rail::Width() : std::round(_width * bevel::DpiScale());
	return column + bevel::Splitter::Thickness();
}

void Sidebar::FollowModules()
{
	modules::IIqSource& source = _receiver.Source();
	if (_sourceWindow == nullptr || !_sourceWindow->BelongsTo(source))
	{
		std::unique_ptr<modules::IModulePanel> panel = _panels.Create(source, _host);
		_sourceWindow = panel != nullptr ? std::make_unique<ModuleWindow>(source, std::move(panel)) : nullptr;
	}

	std::vector<std::unique_ptr<ModuleWindow>> previous = std::exchange(_demodulatorWindows, {});
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _receiver.Demodulators())
	{
		const auto existing = std::ranges::find_if(previous, [&demodulator](const std::unique_ptr<ModuleWindow>& window)
		{
			return window != nullptr && window->BelongsTo(*demodulator);
		});
		if (existing != previous.end())
			_demodulatorWindows.push_back(std::move(*existing));
		else if (std::unique_ptr<modules::IModulePanel> panel = _panels.Create(*demodulator, _host))
		{
			_demodulatorWindows.push_back(
				std::make_unique<ModuleWindow>(*demodulator, std::move(panel), demodulator->Number()));
			_addedWindow = _demodulatorWindows.back().get();
		}
	}
	// It may be gone
	const std::vector<ModuleWindow*> windows = Windows();
	if (std::ranges::find(windows, _flownOutWindow) == windows.end())
		_flownOutWindow = nullptr;
}

std::vector<ModuleWindow*> Sidebar::Windows() const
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
	FollowModules();
	if (_isFolded)
		RenderRail(height, popoverArea);
	else
		RenderColumn(height, popoverArea);
}

void Sidebar::RenderColumn(float height, const ImRect& popoverArea)
{
	const float scale = bevel::DpiScale();
	float width = std::round(_width * scale);
	const ModuleWindow* removed = nullptr;
	if (_column.Begin("RECEIVER", ImVec2(width, height), _isFolded))
	{
		if (_sourceWindow != nullptr)
		{
			const modules::IModule& source = _sourceWindow->Module();
			if (_sourceWindow->Render(popoverArea, _receiver.IsSelected(source)).isHeaderClicked)
				_receiver.Select(source);
		}
		if (_column.Section("DEMODULATORS", _addKey, _addList.IsOpen() ? 1u : 0u) == 0)
			_addList.Open();
		RenderAddList(popoverArea, _addKey.KeyRect(0).GetCenter());
		for (const std::unique_ptr<ModuleWindow>& window : _demodulatorWindows)
		{
			const ModuleWindowClicks clicks = window->Render(popoverArea, _receiver.IsSelected(window->Module()));
			if (clicks.isHeaderClicked)
				_receiver.Select(window->Module());
			if (clicks.isRemoveClicked)
				removed = window.get();
			// It may lie below the end of a full column
			if (window.get() == _addedWindow)
			{
				ImGui::SetScrollHereY(1.0f);
				_addedWindow = nullptr;
			}
		}
	}
	_column.End();
	ImGui::SameLine(0.0f, 0.0f);
	if (_splitter.Render(width, std::round(kMinWidth * scale), std::round(kMaxWidth * scale),
			std::round(kDefaultWidth * scale), height))
		_width = width / scale;
	if (removed != nullptr)
		Remove(*removed);
}

void Sidebar::RenderRail(float height, const ImRect& popoverArea)
{
	// Unfolded later, the column shouldn't jump to it
	_addedWindow = nullptr;
	const std::vector<ModuleWindow*> windows = Windows();
	std::vector<bevel::KeySpec> keys;
	uint32_t onMask = 0;
	size_t flownOutIndex = windows.size();
	for (size_t index = 0; index < windows.size(); ++index)
	{
		keys.push_back(windows[index]->RailKey());
		if (windows[index] == _flownOutWindow)
		{
			onMask |= 1u << index;
			flownOutIndex = index;
		}
	}
	_railWindowKeys.SetKeys(std::move(keys));

	ImGui::PushFont(nullptr, kToolbarFontSize);
	_rail.Begin(height, _isFolded);
	const int clicked = _rail.Keys(_railWindowKeys, onMask);
	const int hovered = _railWindowKeys.HoveredKey();
	if (hovered >= 0)
		ImGui::SetTooltip("%s", windows[static_cast<size_t>(hovered)]->Title().c_str());
	if (_rail.Keys(_railAddKey, _addList.IsOpen() ? 1u : 0u) == 0)
		_addList.Open();
	RenderAddList(popoverArea, _railAddKey.KeyRect(0).GetCenter());
	if (clicked >= 0)
	{
		ModuleWindow& window = *windows[static_cast<size_t>(clicked)];
		_receiver.Select(window.Module());
		window.OpenFlyout();
		_flownOutWindow = &window;
		flownOutIndex = static_cast<size_t>(clicked);
	}
	if (_flownOutWindow != nullptr &&
		!_flownOutWindow->RenderFlyout(popoverArea, _railWindowKeys.KeyRect(flownOutIndex).GetCenter()))
		_flownOutWindow = nullptr;
	_rail.End();
	ImGui::PopFont();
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

void Sidebar::Remove(const ModuleWindow& window)
{
	const modules::IModule* const module = &window.Module();
	if (_flownOutWindow == &window)
		_flownOutWindow = nullptr;
	std::erase_if(_demodulatorWindows, [&window](const std::unique_ptr<ModuleWindow>& each)
	{
		return each.get() == &window;
	});
	const std::span<const std::unique_ptr<modules::IDemodulator>> demodulators = _receiver.Demodulators();
	const auto found = std::ranges::find_if(demodulators, [module](const std::unique_ptr<modules::IDemodulator>& each)
	{
		return each.get() == module;
	});
	if (found != demodulators.end())
		_receiver.RemoveDemodulator(**found);
}

} // namespace ui
