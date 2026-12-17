// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/MainView.hpp"

#include <cmath>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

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

MainView::MainView(const platform::Window& window, const gpu::Device& device, const modules::ModuleRegistry& registry,
	engine::Receiver& receiver, LiveSpectrum& spectrum)
	: _receiver(receiver), _spectrum(spectrum), _playKey("play", {{"play", DrawPlayIcon}}),
	  _sourcePicker(window, registry, receiver), _spectrumView(device)
{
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
		const ImVec2 statusBarPosition = position + ImVec2(0, size.y - StatusBar::Height());
		const ImVec2 available(ImGui::GetContentRegionAvail().x,
			statusBarPosition.y - ImGui::GetStyle().WindowPadding.y - ImGui::GetCursorScreenPos().y);
		const gpu::SpectrumRange span{_receiver.Source().CenterFrequency(), _receiver.Source().SampleRate()};
		_spectrumView.Render(available, span, _spectrum.Trace(), _spectrum.Waterfall());
		_statusBar.Render(statusBarPosition, size.x, _receiver, _sourcePicker.Error());
	}
	ImGui::End();
}

void MainView::RenderTopBar()
{
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	ImGui::PushFont(nullptr, kToolbarFontSize);
	const float barHeight = bevel::KeyGroup::Height();
	RenderPlayKey();
	ImGui::PopFont();
	ImGui::SameLine();
	// The fields are lower than the keys
	ImGui::SetCursorScreenPos(ImVec2(
		ImGui::GetCursorScreenPos().x, origin.y + std::floor((barHeight - bevel::Bevel::FieldHeight()) / 2)));
	_sourcePicker.Render();
	ImGui::SetCursorScreenPos(origin + ImVec2(0, barHeight + ImGui::GetStyle().WindowPadding.y));
}

void MainView::RenderPlayKey()
{
	const bool isRunning = _receiver.IsRunning();
	const bool isAvailable = _receiver.Source().GetStatus().state != modules::SourceState::Unavailable;
	if (_playKey.Render(isRunning ? 1u : 0u, isAvailable ? 0u : 1u) == 0)
	{
		if (isRunning)
			_receiver.Stop();
		else
			_receiver.Start();
	}
	if (_playKey.HoveredKey() == 0)
		ImGui::SetTooltip("%s", isRunning ? "Stop" : "Run");
}

} // namespace ui
