// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/Sidebar.hpp"

#include <algorithm>
#include <cmath>
#include <imgui_bevel/Style.hpp>
#include <utility>

namespace ui
{

constexpr float kWidth = 330.0f; // at 1x scale

float Sidebar::Width() { return std::round(kWidth * bevel::DpiScale()); }

void Sidebar::FollowModules()
{
	std::vector<modules::IModule*> modules = {&_receiver.Source()};
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _receiver.Demodulators())
		modules.push_back(demodulator.get());

	std::vector<std::unique_ptr<ModuleWindow>> previous = std::exchange(_windows, {});
	for (modules::IModule* const module : modules)
	{
		const auto existing = std::ranges::find_if(previous, [module](const std::unique_ptr<ModuleWindow>& window)
		{
			return window && window->BelongsTo(*module);
		});
		if (existing != previous.end())
			_windows.push_back(std::move(*existing));
		else if (std::unique_ptr<modules::IModulePanel> panel = _panels.Create(*module))
			_windows.push_back(std::make_unique<ModuleWindow>(*module, std::move(panel)));
	}
}

void Sidebar::Render(float height, const ImRect& popoverArea)
{
	FollowModules();
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32_BLACK_TRANS);
	const bool isVisible = ImGui::BeginChild("sidebar", ImVec2(Width(), height));
	ImGui::PopStyleColor();
	if (isVisible)
	{
		for (const std::unique_ptr<ModuleWindow>& window : _windows)
		{
			if (window->Render(popoverArea, _receiver.IsSelected(window->Module())))
				_receiver.Select(window->Module());
		}
	}
	ImGui::EndChild();
}

} // namespace ui
