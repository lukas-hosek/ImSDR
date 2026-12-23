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

constexpr std::array kPlayedFormats = {
	dsp::SampleFormat::Ci8, dsp::SampleFormat::Cu8, dsp::SampleFormat::Ci16, dsp::SampleFormat::Cf32};
constexpr const char* kGuessText = "Values are guesses";
// In MS/s, for a rate that is typed. The file's own can be lower.
constexpr double kLowestTypedRate = 1e-3;

// At 1x scale, between the file's name and what it holds
constexpr float kFileNameGap = 3.0f;

PlayerPanel::PlayerPanel(PlayerSource& source, IPanelHost& host) : _source(source), _host(host)
{
	_rateField.SetUnit("MS/s");
	_centerField.SetUnit("MHz");
}

std::string PlayerPanel::Warning() const
{
	const io::SigMfMetadata* const metadata = _source.Metadata();
	return metadata != nullptr && metadata->origin == io::MetadataOrigin::Guess ? kGuessText : "";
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
	return IqCorrections::IsBalanced(_source.Metadata()->description) ?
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
	if (const io::SigMfMetadata* const metadata = _source.Metadata())
	{
		bevel::Form::Caption(std::format("{} · {:g} MS/s · centre {:.3f} MHz", dsp::NameOf(metadata->format),
			metadata->sampleRate / 1e6, _source.CenterFrequency() / 1e6).c_str());
	}
	else
		bevel::Form::Caption(_source.GetStatus().error.CString());
}

const char* PlayerPanel::OriginText() const
{
	const io::SigMfMetadata* const metadata = _source.Metadata();
	if (metadata == nullptr)
		return "No file";
	switch (metadata->origin)
	{
	case io::MetadataOrigin::Metadata: return "Read from .sigmf-meta";
	case io::MetadataOrigin::FileName: return "Read from the file's name";
	case io::MetadataOrigin::Guess: return kGuessText;
	case io::MetadataOrigin::Edited: return "Changed here";
	}
	return "";
}

void PlayerPanel::DrawFormat(dsp::SampleFormat& format)
{
	std::array<std::string, kPlayedFormats.size()> names;
	std::ranges::transform(kPlayedFormats, names.begin(), dsp::NameOf);
	int selected = -1; // without a file
	if (_source.Metadata() != nullptr)
		selected = static_cast<int>(std::ranges::find(kPlayedFormats, format) - kPlayedFormats.begin());
	bevel::Form::Row("Samples", kSettingsControlColumn);
	const bevel::GreyedOut greyedOut(!CanEditValues());
	if (_formatList.Render(selected, names))
		format = kPlayedFormats[static_cast<size_t>(selected)];
}

void PlayerPanel::DrawSettings()
{
	const FileValues played = _source.Values();
	FileValues values = played;
	bevel::Form::Section("FILE");
	DrawFormat(values.format);
	bevel::Form::Row("Rate", kSettingsControlColumn);
	{
		const bevel::GreyedOut greyedOut(!CanEditValues());
		double rate = values.sampleRate / 1e6;
		if (_rateField.Render(rate, kLowestTypedRate, io::kHighestSampleRate / 1e6))
			values.sampleRate = rate * 1e6;
	}
	bevel::Form::Row("Centre", kSettingsControlColumn);
	{
		const bevel::GreyedOut greyedOut(!CanEditValues());
		double center = values.centerFrequency / 1e6;
		if (_centerField.Render(center, 0, 1e5))
			values.centerFrequency = center * 1e6;
	}
	bevel::Form::Rule(kSettingsRuleMargin);

	if (bevel::Form::ButtonRow(OriginText(), _openButton))
		_host.AskForFile(_source);
	if (ImGui::IsItemHovered())
		bevel::Tooltip("Another file, or this one again as it is");
	if (values != played)
	{
		PlayerSettings settings = _source.Settings();
		settings.editedValues = values;
		_source.SetSettings(settings);
	}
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
