// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ModuleWindow.hpp"

#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <string>

namespace ui
{

// At 1x scale
constexpr float kSettingsWidth = 330.0f;
constexpr float kFlyoutWidth = 310.0f;

// In the order of their keys in the header
static std::vector<bevel::KeySpec> MakeHeaderKeys(const modules::IModulePanel& panel, bool isRemovable)
{
	std::vector<bevel::KeySpec> keys;
	if (panel.HasSettings())
		keys.push_back({.label = {}, .icon = bevel::icons::DrawCog});
	if (isRemovable)
		keys.push_back({.label = {}, .icon = bevel::icons::DrawCross});
	return keys;
}

ModuleWindow::ModuleWindow(const modules::IModule& module, std::unique_ptr<modules::IModulePanel> panel, int number)
	: _module(module), _panel(std::move(panel)), _number(number),
	  _window("window", MakeHeaderKeys(*_panel, number > 0)), _flyoutKeys("keys", MakeHeaderKeys(*_panel, false)),
	  _flyout("flyout", kFlyoutWidth), _settings("settings", kSettingsWidth)
{
}

bevel::KeySpec ModuleWindow::RailKey() const
{
	return {.label = {}, .icon = _panel->RailIcon(), .badge = _number > 0 ? std::to_string(_number) : std::string()};
}

ModuleWindowClicks ModuleWindow::Render(const ImRect& popoverArea, bool isSelected)
{
	// Every window has the same controls
	ImGui::PushID(&_module);
	const uint32_t onMask = _settings.IsOpen() ? 1u : 0u;
	if (_window.Begin(_panel->Title().c_str(), _panel->Summary().c_str(), _isOpen, onMask, isSelected))
		_panel->DrawBody();
	_window.End();
	// The key that removes it comes last
	const int clicked = _window.ClickedKey();
	const ModuleWindowClicks clicks = {
		.isHeaderClicked = _window.IsHeaderClicked(),
		.isRemoveClicked = _number > 0 && clicked == (_panel->HasSettings() ? 1 : 0),
	};
	if (_panel->HasSettings())
	{
		if (clicked == 0)
			_settings.Open();
		RenderSettings(popoverArea, _window.KeyRect(0).GetCenter());
	}
	ImGui::PopID();
	return clicks;
}

void ModuleWindow::OpenFlyout()
{
	ImGui::PushID(&_module);
	_flyout.Open();
	ImGui::PopID();
}

bool ModuleWindow::RenderFlyout(const ImRect& area, ImVec2 anchor)
{
	ImGui::PushID(&_module);
	const bool isOpen = _flyout.Begin(area, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom);
	if (isOpen)
	{
		const int clicked = bevel::Form::Section(_panel->Title().c_str(), _flyoutKeys, _settings.IsOpen() ? 1u : 0u);
		_panel->DrawBody();
		if (_panel->HasSettings())
		{
			if (clicked == 0)
				_settings.Open();
			// Beside the flyout, which stays open
			const float right = ImGui::GetCurrentWindow()->Rect().Max.x + bevel::Bevel::PopoverAnchorGap();
			RenderSettings(ImRect(right, area.Min.y, area.Max.x, area.Max.y), _flyoutKeys.KeyRect(0).GetCenter());
		}
		_flyout.End();
	}
	ImGui::PopID();
	return isOpen;
}

void ModuleWindow::RenderSettings(const ImRect& area, ImVec2 anchor)
{
	if (_settings.Begin(area, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom))
	{
		_panel->DrawSettings();
		_settings.End();
	}
}

} // namespace ui
