// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ModuleWindow.hpp"

#include <imgui_bevel/Icons.hpp>

namespace ui
{

constexpr float kSettingsWidth = 330.0f; // at 1x scale

// In the order of their keys in the header
static std::vector<bevel::KeySpec> MakeHeaderKeys(const modules::IModulePanel& panel)
{
	std::vector<bevel::KeySpec> keys;
	if (panel.HasSettings())
		keys.push_back({"settings", bevel::icons::DrawCog});
	return keys;
}

ModuleWindow::ModuleWindow(const modules::IModule& module, std::unique_ptr<modules::IModulePanel> panel)
	: _module(module), _panel(std::move(panel)), _window("window", MakeHeaderKeys(*_panel)),
	  _settings("settings", kSettingsWidth)
{
}

bool ModuleWindow::Render(const ImRect& popoverArea, bool isSelected)
{
	// Every window has the same controls
	ImGui::PushID(&_module);
	if (_window.Begin(
			_panel->Title().c_str(), _panel->Summary().c_str(), _isOpen, _settings.IsOpen() ? 1u : 0u, isSelected))
		_panel->DrawBody();
	_window.End();
	const bool isHeaderClicked = _window.IsHeaderClicked();

	if (_panel->HasSettings())
	{
		if (_window.ClickedKey() == 0)
			_settings.Open();
		const ImVec2 anchor = _window.KeyRect(0).GetCenter();
		if (_settings.Begin(popoverArea, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom))
		{
			_panel->DrawSettings();
			_settings.End();
		}
	}
	ImGui::PopID();
	return isHeaderClicked;
}

} // namespace ui
