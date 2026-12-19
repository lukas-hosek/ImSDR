// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerPanel.hpp"

#include "base/Paths.hpp"
#include "modules/panels/RecordingText.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>

namespace modules
{

// What the user can choose in place of the file's own format
constexpr std::array kChosenFormats = {
	dsp::SampleFormat::Ci8, dsp::SampleFormat::Cu8, dsp::SampleFormat::Ci16, dsp::SampleFormat::Cf32};

// At 1x scale, between the file's name and what it holds
constexpr float kFileNameGap = 3.0f;

PlayerPanel::PlayerPanel(PlayerSource& source, IPanelHost& host) : _source(source), _host(host)
{
	_rateField.SetUnit("MS/s");
	_centerField.SetUnit("MHz");
}

std::string PlayerPanel::Summary() const
{
	return _source.File().empty() ? "no file" : base::ToUtf8(_source.File().filename());
}

void PlayerPanel::DrawBody()
{
	PlayerSettings settings = _source.Settings();
	DrawFile();
	_correctionKeys.Render(settings.corrections, BalancerObstacle());
	_decimationKeys.Render(settings.decimation, IsLocked());
	bevel::Form::Row("Loop", kPanelControlColumn);
	_loopBox.Render(settings.loop, settings.loop ? "on" : "off");
	if (IsLocked())
		bevel::Form::LockNote(LockText(_source.LockHolder()).c_str());
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

const char* PlayerPanel::BalancerObstacle() const
{
	if (_source.CanBalance())
		return nullptr;
	return IqCorrections::IsBalanced(_source.FileMetadata()->description) ?
		"The images were removed when it was recorded" :
		"Not for a slice: its images are mirrored around the centre of the whole span";
}

void PlayerPanel::DrawFile() const
{
	if (!_source.File().empty())
	{
		// Closer to the line below it than the rows of the form are to each other
		ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, std::round(kFileNameGap * bevel::DpiScale()));
		ImGui::PushFont(nullptr, bevel::GetStyle().fonts.smallSize);
		bevel::Paragraph(base::ToUtf8(_source.File().filename()).c_str(), ImGui::GetContentRegionAvail().x);
		ImGui::PopFont();
		ImGui::PopStyleVar();
	}
	if (const io::SigMfMetadata* const metadata = _source.PlayedMetadata())
	{
		bevel::Form::Caption(std::format("{} · {:g} MS/s · centre {:.3f} MHz", dsp::NameOf(metadata->format),
			metadata->sampleRate / 1e6, _source.CenterFrequency() / 1e6).c_str());
	}
	else
		bevel::Form::Caption(_source.GetStatus().error.CString());
}

void PlayerPanel::DrawSettings()
{
	PlayerSettings settings = _source.Settings();
	FileOverrides& overrides = settings.overrides;
	bevel::Form::Section("FILE");
	const io::SigMfMetadata* const played = _source.PlayedMetadata();
	DrawFormat(overrides);
	bevel::Form::Row("Rate", kSettingsControlColumn);
	{
		const bevel::GreyedOut greyedOut(!CanCorrectFile());
		double rate = played != nullptr ? played->sampleRate / 1e6 : 0;
		if (_rateField.Render(rate, PlayerSource::kMinSampleRate / 1e6, PlayerSource::kMaxSampleRate / 1e6))
			overrides.sampleRate = rate * 1e6;
	}
	bevel::Form::Row("Centre", kSettingsControlColumn);
	{
		const bevel::GreyedOut greyedOut(!CanCorrectFile());
		double center = _source.CenterFrequency() / 1e6;
		if (_centerField.Render(center, 0, 1e5))
			overrides.centerFrequency = center * 1e6;
	}
	bevel::Form::Rule(kSettingsRuleMargin);

	const bool isChanged = !overrides.IsEmpty();
	if (bevel::Form::ButtonRow(isChanged ? "Changed here" : "Read from .sigmf-meta", _openButton))
		_host.AskForFile(_source);
	if (ImGui::IsItemHovered())
		bevel::Tooltip("Another file, or this one again as it is");
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void PlayerPanel::DrawFormat(FileOverrides& overrides)
{
	const io::SigMfMetadata* const file = _source.FileMetadata();
	_formatOptions.clear();
	_formatOptions.push_back(
		{.label = file != nullptr ? std::format("{} · from SigMF", dsp::NameOf(file->format)) : "from SigMF"});
	for (const dsp::SampleFormat format : kChosenFormats)
		_formatOptions.push_back({.label = std::string(dsp::NameOf(format))});

	const auto chosen = std::ranges::find(kChosenFormats, overrides.format.value_or(dsp::SampleFormat::Cf32));
	const int selected = overrides.format ? static_cast<int>(chosen - kChosenFormats.begin()) + 1 : 0;
	bevel::Form::Row("Samples", kSettingsControlColumn);
	const bevel::GreyedOut greyedOut(!CanCorrectFile());
	const int picked =
		_formatList.Render(_formatOptions[static_cast<size_t>(selected)].label, selected, _formatOptions);
	if (picked == 0)
		overrides.format.reset();
	else if (picked > 0)
		overrides.format = kChosenFormats[static_cast<size_t>(picked - 1)];
}

void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(std::make_unique<PlayerProvider>());
	panels.Add(PlayerSource::kTypeId, [](IModule& module, IPanelHost& host) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<PlayerPanel>(static_cast<PlayerSource&>(module), host);
	});
}

} // namespace modules
