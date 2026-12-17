// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/MainView.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Splitter.hpp>
#include <imgui_bevel/Style.hpp>
#include <optional>

namespace ui
{

// At 1x scale
constexpr float kToolbarFontSize = 15.0f;

// "RADIO 1", as in the title of the module's window
static std::string DialLabel(const modules::IDemodulator& demodulator)
{
	std::string label = std::format("{} {}", demodulator.TypeId(), demodulator.Number());
	std::ranges::transform(label, label.begin(), [](char letter)
	{
		return letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 'a' + 'A') : letter;
	});
	return label;
}

MainView::MainView(const platform::Window& window, const gpu::Device& device, const modules::ModuleRegistry& registry,
	const modules::PanelRegistry& panels, engine::Receiver& receiver, LiveSpectrum& spectrum)
	: _receiver(receiver), _spectrum(spectrum), _playKey("play", {{"play", bevel::icons::DrawPlay}}),
	  _sourcePicker(window, registry, receiver), _sdrDial("sdr", "SDR"), _converterPicker(receiver),
	  _sidebar(panels, receiver), _spectrumView(device)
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
		// Before anything can change it, because the trace and the waterfall only follow in the next frame
		const gpu::SpectrumRange span{_receiver.CenterFrequency(), _receiver.Source().SampleRate()};
		const ImVec2 padding = ImGui::GetStyle().WindowPadding;
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 statusBarPosition = position + ImVec2(0, size.y - StatusBar::Height());
		const ImRect mainArea(ImVec2(origin.x, origin.y + TopBarHeight() + padding.y),
			ImVec2(position.x + size.x - padding.x, statusBarPosition.y - padding.y));
		ImRect viewArea = mainArea;
		viewArea.Min.x += Sidebar::Width() + bevel::Splitter::Thickness();
		RenderTopBar(mainArea);
		ImGui::SetCursorScreenPos(mainArea.Min);
		_sidebar.Render(mainArea.GetHeight(), viewArea);
		ImGui::SetCursorScreenPos(viewArea.Min);
		const std::optional<double> center =
			_spectrumView.Render(viewArea.GetSize(), span, _spectrum.Trace(), _spectrum.Waterfall());
		if (center)
			_receiver.TuneSdr(*center);
		_statusBar.Render(statusBarPosition, size.x, _receiver, _sourcePicker.Error());
	}
	ImGui::End();
}

float MainView::TopBarHeight()
{
	ImGui::PushFont(nullptr, kToolbarFontSize);
	const float height = bevel::KeyGroup::Height();
	ImGui::PopFont();
	return height;
}

void MainView::RenderTopBar(const ImRect& mainArea)
{
	const float top = ImGui::GetCursorScreenPos().y;
	const auto placeNext = [top](float offset)
	{
		ImGui::SameLine();
		ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, top + offset));
	};
	ImGui::PushFont(nullptr, kToolbarFontSize);
	RenderPlayKey();
	// The fields are lower than the keys
	placeNext(std::floor((TopBarHeight() - bevel::Bevel::FieldHeight()) / 2));
	_sourcePicker.Render();
	placeNext(0);
	RenderSdrDial();
	placeNext(0);
	_converterPicker.Render(mainArea);
	placeNext(0);
	RenderDemodulatorDial();
	ImGui::PopFont();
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

void MainView::RenderSdrDial()
{
	const bool isFile = _receiver.Source().AsFileSource() != nullptr;
	const bool canTune = _receiver.CanTune();
	const bevel::DialState state = isFile ? bevel::DialState::Disabled
		: canTune ? bevel::DialState::Normal : bevel::DialState::Locked;
	const modules::FrequencyRange range = _receiver.CenterRange();
	int64_t frequency = std::llround(_receiver.CenterFrequency());
	if (_sdrDial.Render(frequency, std::llround(range.lowest), std::llround(range.highest), state))
		_receiver.TuneSdr(static_cast<double>(frequency));
}

void MainView::RenderDemodulatorDial()
{
	modules::IDemodulator* const demodulator = _receiver.SelectedDemodulator();
	modules::ITunable* const tunable = demodulator != nullptr ? demodulator->AsTunable() : nullptr;
	_demodulatorDial.SetLabel(tunable != nullptr ? DialLabel(*demodulator) : "DEMOD");
	const bool isTunable = tunable != nullptr && _receiver.HasSpan();
	const modules::FrequencyRange range =
		isTunable ? _receiver.CenterRange(*tunable) : modules::FrequencyRange{};
	int64_t frequency = tunable != nullptr ? std::llround(tunable->GetBand().center) : 0;
	if (_demodulatorDial.Render(frequency, std::llround(range.lowest), std::llround(range.highest),
			isTunable ? bevel::DialState::Normal : bevel::DialState::Disabled))
		_receiver.TuneBand(*tunable, static_cast<double>(frequency));
}

} // namespace ui
