// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/player/PlayerPanel.hpp"

#include "base/Paths.hpp"

#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>

namespace modules
{

std::string PlayerPanel::Summary() const
{
	return _source.File().empty() ? "no file" : base::ToUtf8(_source.File().filename());
}

void PlayerPanel::DrawBody()
{
	PlayerSettings settings = _source.Settings();
	DrawFile();
	_decimationKeys.Render(settings.decimation);
	bevel::Form::Row("Loop", kPanelControlColumn);
	_loopBox.Render(settings.loop, settings.loop ? "on" : "off");
	if (settings != _source.Settings())
		_source.SetSettings(settings);
}

void PlayerPanel::DrawFile() const
{
	if (!_source.File().empty())
	{
		ImGui::PushTextWrapPos(0);
		ImGui::TextUnformatted(base::ToUtf8(_source.File().filename()).c_str());
		ImGui::PopTextWrapPos();
	}
	if (const io::SigMfMetadata* const metadata = _source.FileMetadata())
	{
		bevel::Form::Caption(std::format("{} · {:g} MS/s · centre {:.3f} MHz", dsp::NameOf(metadata->format),
			metadata->sampleRate / 1e6, _source.CenterFrequency() / 1e6).c_str());
	}
	else
		bevel::Form::Caption(_source.GetStatus().error.CString());
}

void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels)
{
	modules.Add(std::make_unique<PlayerProvider>());
	panels.Add(PlayerSource::kTypeId, [](IModule& module) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<PlayerPanel>(static_cast<PlayerSource&>(module));
	});
}

} // namespace modules
