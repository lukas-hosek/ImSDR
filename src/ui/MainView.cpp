// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/MainView.hpp"

#include <format>
#include <imgui_bevel/EtchedPanel.hpp>
#include <imgui_bevel/Style.hpp>
#include <imgui_bevel/ThemeRegistry.hpp>
#include <utility>

namespace ui
{

// At 1x scale
constexpr float kToolbarFontSize = 15.0f;

void DrawPlayIcon(ImDrawList* draw, const ImRect& key, ImU32 color)
{
	const float scale = bevel::DpiScale();
	const ImVec2 centre = key.GetCenter();
	// Optically centred: a triangle's mass sits left of its bounding box centre
	draw->AddTriangleFilled(centre + ImVec2(-3.5f, -4.5f) * scale, centre + ImVec2(4.5f, 0.0f) * scale,
		centre + ImVec2(-3.5f, 4.5f) * scale, color);
}

MainView::MainView(std::string deviceName)
	: _deviceName(std::move(deviceName)), _runKey("run", {{"run", DrawPlayIcon}})
{
	bevel::ApplyTheme(bevel::Themes()[_themeIndex]);
}

void MainView::Render(ImVec2 position, ImVec2 size)
{
	ImGui::SetNextWindowPos(position);
	ImGui::SetNextWindowSize(size);
	constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("##main", nullptr, kFlags))
	{
		RenderTopBar();
		const float statusBarHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y;
		{
			const bevel::EtchedPanel panel(
				"spectrum", ImVec2(0.0f, ImGui::GetContentRegionAvail().y - statusBarHeight));
		}
		RenderStatusBar();
	}
	ImGui::End();
}

void MainView::RenderTopBar()
{
	ImGui::PushFont(nullptr, kToolbarFontSize);
	if (_runKey.Render(_running ? 1u : 0u) == 0)
		_running = !_running;
	ImGui::PopFont();
	if (_runKey.HoveredKey() == 0)
		ImGui::SetTooltip("%s", _running ? "Stop" : "Run");
}

void MainView::RenderStatusBar()
{
	ImGui::PushStyleColor(ImGuiCol_Text, bevel::GetStyle().colors.mutedText);
	const std::string status = std::format(
		"{} · {} · {:.0f} fps", _running ? "Running" : "Stopped", _deviceName, ImGui::GetIO().Framerate);
	ImGui::TextUnformatted(status.c_str());
	ImGui::PopStyleColor();

	_themePicker.SetHeight(ImGui::GetTextLineHeight());
	ImGui::SameLine(ImGui::GetContentRegionMax().x - _themePicker.Width());
	const int picked = _themePicker.Render(_themeIndex);
	if (picked >= 0)
	{
		_themeIndex = static_cast<size_t>(picked);
		bevel::ApplyTheme(bevel::Themes()[_themeIndex]);
	}
}

} // namespace ui
