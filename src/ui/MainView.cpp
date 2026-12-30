// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/MainView.hpp"

#include "modules/panels/RecordingText.hpp"
#include "ui/Drawing.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Splitter.hpp>
#include <imgui_bevel/Style.hpp>
#include <optional>
#include <utility>

namespace ui
{

// Between the waterfall and the transport bar, at 1x scale
constexpr float kTransportBarGap = 8;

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
	const modules::PanelRegistry& panels, engine::Receiver& receiver, engine::BookmarkStore& bookmarks,
	LiveSpectrum& spectrum)
	: _window(window), _receiver(receiver), _bookmarkStore(bookmarks), _spectrum(spectrum),
	  _playKey("play", {{"play", bevel::icons::DrawPlay}}),
	  _sourcePicker(window, registry, receiver, _openRefusedDialog),
	  _panelHost(window, device, _sourcePicker, receiver),
	  _sdrDial("sdr", "SDR"), _converterPicker(receiver), _offsetLockKey(receiver), _bookmarks(receiver, bookmarks),
	  _sidebar(registry, panels, _panelHost, receiver), _spectrumView(device), _transportBar(receiver, bookmarks)
{
}

void MainView::Render(ImVec2 position, ImVec2 size)
{
	ImGui::SetNextWindowPos(position);
	ImGui::SetNextWindowSize(size);
	constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse;
	_panelHost.Update();
	if (ImGui::Begin("##main", nullptr, kFlags))
	{
		// Before anything can change it, because the trace and the waterfall only follow in the next frame
		const gpu::SpectrumRange span{_receiver.CenterFrequency(), _receiver.Source().SampleRate()};
		if (const std::optional<modules::Band> tuned = _receiver.TakeTunedBand())
			_spectrumView.Show(*tuned, span);
		const ImVec2 padding = ImGui::GetStyle().WindowPadding;
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 statusBarPosition = position + ImVec2(0, size.y - StatusBar::Height());
		const ImRect mainArea(ImVec2(origin.x, origin.y + TopBarHeight() + padding.y),
			ImVec2(position.x + size.x - padding.x, statusBarPosition.y - padding.y));
		ImRect viewArea = mainArea;
		viewArea.Min.x += _sidebar.Width();
		RenderTopBar(mainArea);
		// Under the waterfall while a file is played
		const bool hasTransportBar = _receiver.Source().AsFileSource() != nullptr;
		ImRect spectrumArea = viewArea;
		if (hasTransportBar)
			spectrumArea.Max.y -= TransportBar::Height() + Scaled(kTransportBarGap);
		ImGui::SetCursorScreenPos(mainArea.Min);
		_sidebar.Render(mainArea.GetHeight(), viewArea);
		ImGui::SetCursorScreenPos(spectrumArea.Min);
		CollectBands();
		const SpectrumViewActions actions = _spectrumView.Render(spectrumArea.GetSize(), span,
			_offsetLockKey.DragGrid(), _spectrum.Trace(), _spectrum.Waterfall(), _bands, _bookmarks.Tags());
		if (actions.sdrCenter)
			_receiver.TuneSdr(*actions.sdrCenter);
		if (actions.band)
			ApplyBandAction(*actions.band);
		if (actions.bookmark)
			_bookmarks.Apply(*actions.bookmark);
		if (hasTransportBar)
		{
			ImGui::SetCursorScreenPos(ImVec2(viewArea.Min.x, viewArea.Max.y - TransportBar::Height()));
			_transportBar.Render(viewArea.GetWidth(), _sourcePicker.FirstSdr(), spectrumArea);
		}
		_statusBar.Render(
			statusBarPosition, size.x, _receiver, _spectrum.Reader()->Health(), Error(), mainArea);
		// It would take the clicks from the dialog about the recordings that are being finished
		if (!_receiver.IsClosing())
			_openRefusedDialog.Render(ImRect(position, position + size));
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
	const float spacing = ImGui::GetStyle().ItemSpacing.x;
	const float displayLeft = mainArea.Max.x - _displayPopover.KeyWidth();
	const float bookmarksLeft = displayLeft - spacing - _bookmarks.KeysWidth();
	// In a narrow window, what doesn't fit is cut off. It would otherwise take the clicks on the keys drawn over it.
	const ImRect clip = ImGui::GetCurrentWindow()->ClipRect;
	ImGui::PushClipRect(clip.Min, ImVec2(bookmarksLeft - spacing, clip.Max.y), true);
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
	placeNext(0);
	_offsetLockKey.Render();
	ImGui::PopClipRect();
	// At the right end
	ImGui::SameLine();
	ImGui::SetCursorScreenPos(ImVec2(bookmarksLeft, top));
	_bookmarks.Render(mainArea);
	ImGui::SameLine();
	ImGui::SetCursorScreenPos(ImVec2(displayLeft, top));
	RenderDisplayPopover(mainArea);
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
		bevel::Tooltip(isRunning ? "Stop" : "Run");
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
	ExplainLock(_sdrDial, state);
}

void MainView::RenderDemodulatorDial()
{
	const modules::IDemodulator* const demodulator = _receiver.SelectedDemodulator();
	modules::ITunable* const tunable = _receiver.Selected().AsTunable();
	_demodulatorDial.SetLabel(tunable == nullptr ? "DEMOD"
		: demodulator != nullptr ? DialLabel(*demodulator) : "IQ SLICE");
	const bool isTunable = tunable != nullptr && _receiver.HasSpan();
	const modules::FrequencyRange range =
		isTunable ? _receiver.CenterRange(*tunable) : modules::FrequencyRange{};
	int64_t frequency = tunable != nullptr ? std::llround(tunable->GetBand().center) : 0;
	const bevel::DialState state = tunable == nullptr ? bevel::DialState::Empty
		: !isTunable ? bevel::DialState::Disabled
		: tunable->CanTune() ? bevel::DialState::Normal : bevel::DialState::Locked;
	if (_demodulatorDial.Render(frequency, std::llround(range.lowest), std::llround(range.highest), state))
		_receiver.TuneBand(*tunable, static_cast<double>(frequency));
	ExplainLock(_demodulatorDial, state);
}

void MainView::ExplainLock(const bevel::FrequencyDial& dial, bevel::DialState state) const
{
	if (state == bevel::DialState::Locked && dial.IsHovered())
		bevel::Tooltip(modules::LockText(_receiver.LockHolder()).c_str());
}

void MainView::RenderDisplayPopover(const ImRect& popoverArea)
{
	DisplaySettings settings = GetDisplaySettings();
	const DisplaySettings before = settings;
	const DisplayFacts facts{
		.sampleRate = _receiver.Source().SampleRate(),
		.refreshRate = _window.RefreshRate(),
		.waterfallRows = _spectrumView.WaterfallRows(),
	};
	_displayPopover.Render(popoverArea, settings, facts);
	if (settings != before)
		SetDisplaySettings(settings);
}

DisplaySettings MainView::GetDisplaySettings() const
{
	return {_spectrum.Settings(), _spectrumView.settings.palette, _refreshesPerFrame};
}

void MainView::SetDisplaySettings(const DisplaySettings& settings)
{
	_spectrum.SetSettings(settings.spectrum);
	_spectrumView.settings.palette = settings.palette;
	_refreshesPerFrame = settings.refreshesPerFrame;
}

void MainView::ShowRefusedFile(const std::filesystem::path& file, std::string reason)
{
	_openRefusedDialog.Show(file, std::move(reason));
}

ViewState MainView::GetState() const
{
	const SpectrumViewSettings& spectrumView = _spectrumView.settings;
	return {
		.theme = _statusBar.ThemeName(),
		.display = GetDisplaySettings(),
		.minDb = spectrumView.minDb,
		.maxDb = spectrumView.maxDb,
		.spectrumShare = spectrumView.spectrumShare,
		.sidebar = _sidebar.GetState(),
	};
}

void MainView::SetState(const ViewState& state)
{
	_statusBar.SetTheme(state.theme);
	DisplaySettings display = state.display;
	display.Validate();
	SetDisplaySettings(display);
	_spectrumView.settings.SetLevels(state.minDb, state.maxDb);
	_spectrumView.settings.spectrumShare = std::clamp(state.spectrumShare, 0.0f, 1.0f);
	_sidebar.SetState(state.sidebar);
}

std::string MainView::Error() const
{
	if (!_panelHost.Error().empty() || _bookmarkStore.SaveError().empty())
		return _panelHost.Error();
	return std::format("The bookmarks can't be saved: {}", _bookmarkStore.SaveError());
}

void MainView::CollectBands()
{
	_bands.clear();
	_bandOwners.clear();
	const auto add = [this](modules::IModule& owner, const std::string& number)
	{
		const modules::ITunable* const tunable = owner.AsTunable();
		if (tunable == nullptr)
			return;
		const modules::Band band = tunable->GetBand();
		_bandOwners.push_back(&owner);
		_bands.push_back({
			.band = band,
			.tag = std::format("{}{} · {:.3f}", number, tunable->ShortLabel(), band.center / 1e6),
			.snapStep = tunable->SnapStep(),
			.isSelected = _receiver.IsSelected(owner),
			.canMove = tunable->CanTune(),
			.canSetEdges = tunable->CanSetEdges(),
		});
	};
	// The number tells them apart only where there is more than one
	const bool isNumbered = _receiver.Demodulators().size() > 1;
	for (const std::unique_ptr<modules::IDemodulator>& demodulator : _receiver.Demodulators())
		add(*demodulator, isNumbered ? std::format("{} · ", demodulator->Number()) : "");
	add(_receiver.Recorder(), "");
}

void MainView::ApplyBandAction(const BandAction& action)
{
	modules::IModule& owner = *_bandOwners.at(action.marker);
	modules::ITunable& tunable = *owner.AsTunable();
	switch (action.kind)
	{
	case BandAction::Kind::Select:
		_receiver.Select(owner);
		break;
	case BandAction::Kind::Move:
		_receiver.MoveBand(tunable, action.center);
		break;
	case BandAction::Kind::Tune:
		_receiver.TuneBandWithSdr(tunable, action.center);
		break;
	case BandAction::Kind::SetEdge:
		_receiver.SetBandEdge(tunable, action.edge, action.offset);
		break;
	}
}

} // namespace ui
